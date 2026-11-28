// tasks.cpp - work for the game and the render thread (todo D3, REPORT 3.232). See sw/tasks.hpp.

#include "sw/services/tasks.hpp"

#include "sw/render/render.hpp"
#include "sw/core/runtime.hpp"

#include <windows.h>

#include <atomic>
#include <mutex>
#include <vector>

namespace sw::tasks {

namespace {

struct Task {
    std::uint64_t id;
    Fn fn;
    void* ctx;
    unsigned wait;     // frames until it runs
    unsigned period;   // 0 = once
};

struct Lane {
    std::mutex m;
    std::vector<Task> tasks;
    Stats stats;
    double budget_ms = 2.0;
    std::atomic<void*> running_ctx{nullptr};
    std::atomic<bool> hooked{false};
};

Lane g_lanes[2];
std::atomic<std::uint64_t> g_next{1};
std::atomic<bool> g_started{false};
double g_tick_ms = 0;

Lane& lane(Queue q) { return g_lanes[static_cast<int>(q) == 1 ? 1 : 0]; }

double now_ms() {
    static LARGE_INTEGER freq = [] {
        LARGE_INTEGER f;
        QueryPerformanceFrequency(&f);
        return f;
    }();
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return static_cast<double>(t.QuadPart) * 1000.0 / static_cast<double>(freq.QuadPart);
}

Handle add(Queue q, Fn fn, void* ctx, unsigned delay, unsigned period) {
    if (!fn) return {};
    Lane& l = lane(q);
    std::lock_guard<std::mutex> lock(l.m);
    if (l.tasks.size() >= kCapacity) {
        ++l.stats.rejected;
        return {};
    }
    const std::uint64_t id = g_next.fetch_add(1);
    l.tasks.push_back({id, fn, ctx, delay, period});
    ++l.stats.posted;
    return Handle{id};
}

void game_tick(void*, void*) { pump(Queue::game); }
void render_tick(void*, void*) { pump(Queue::render); }

}  // namespace

Handle post(Queue q, Fn fn, void* ctx, unsigned delay_frames) { return add(q, fn, ctx, delay_frames, 0); }
Handle every(Queue q, Fn fn, void* ctx, unsigned period_frames) {
    return add(q, fn, ctx, period_frames ? period_frames - 1 : 0, period_frames ? period_frames : 1);
}

bool cancel(Handle h) {
    if (!h) return false;
    for (Lane& l : g_lanes) {
        std::lock_guard<std::mutex> lock(l.m);
        for (std::size_t i = 0; i < l.tasks.size(); ++i)
            if (l.tasks[i].id == h.id) {
                l.tasks.erase(l.tasks.begin() + static_cast<std::ptrdiff_t>(i));
                ++l.stats.cancelled;
                return true;
            }
    }
    return false;
}

void cancel_context(void* ctx) {
    for (Lane& l : g_lanes) {
        {
            std::lock_guard<std::mutex> lock(l.m);
            for (std::size_t i = l.tasks.size(); i-- > 0;)
                if (l.tasks[i].ctx == ctx) {
                    l.tasks.erase(l.tasks.begin() + static_cast<std::ptrdiff_t>(i));
                    ++l.stats.cancelled;
                }
        }
        // a task of this context may be running on the queue's thread right now: wait until it is done
        while (l.running_ctx.load() == ctx && ctx) Sleep(1);
    }
}

void set_budget_ms(Queue q, double ms) {
    Lane& l = lane(q);
    std::lock_guard<std::mutex> lock(l.m);
    l.budget_ms = ms > 0 ? ms : 2.0;
}

Stats stats(Queue q) {
    Lane& l = lane(q);
    std::lock_guard<std::mutex> lock(l.m);
    Stats s = l.stats;
    s.pending = l.tasks.size();
    return s;
}

void pump(Queue q) {
    Lane& l = lane(q);
    std::vector<Task> due;
    double budget = 2.0;
    {
        std::lock_guard<std::mutex> lock(l.m);
        budget = l.budget_ms;
        for (std::size_t i = 0; i < l.tasks.size();) {
            Task& t = l.tasks[i];
            if (t.wait > 0) {
                --t.wait;
                ++i;
                continue;
            }
            due.push_back(t);
            if (t.period) {
                t.wait = t.period - 1;
                ++i;
            } else {
                l.tasks.erase(l.tasks.begin() + static_cast<std::ptrdiff_t>(i));
            }
        }
    }
    for (const Task& t : due) {
        {   // cancelled after it was taken (by another thread): skip
            std::lock_guard<std::mutex> lock(l.m);
            bool alive = !t.period;
            for (const auto& x : l.tasks) alive = alive || x.id == t.id;
            if (!alive) continue;
            l.running_ctx.store(t.ctx);
        }
        const double t0 = now_ms();
        t.fn(t.ctx);
        const double ms = now_ms() - t0;
        l.running_ctx.store(nullptr);
        std::lock_guard<std::mutex> lock(l.m);
        ++l.stats.ran;
        if (ms > budget) ++l.stats.over_budget;
        if (ms > l.stats.slowest_ms) l.stats.slowest_ms = ms;
    }
}

bool start() {
    if (g_started.exchange(true)) return running(Queue::game) || running(Queue::render);
    auto& rt = Runtime::get();
    if (rt.attached() || rt.attach()) {
        std::string error;
        if (rt.hook_rva(kRvaGameUpdate, &game_tick, nullptr, error) == HookStatus::ok) lane(Queue::game).hooked = true;
    }
    if (render::watch() && render::on_frame_end(&render_tick, nullptr)) lane(Queue::render).hooked = true;
    (void)g_tick_ms;
    return running(Queue::game) || running(Queue::render);
}

void stop() {
    if (!g_started.exchange(false)) return;
    auto& rt = Runtime::get();
    if (lane(Queue::game).hooked.exchange(false)) {
        std::string error;
        if (const void* at = rt.at_rva(kRvaGameUpdate))
            Hook::remove_callback(const_cast<void*>(at), &game_tick, nullptr, error);
    }
    lane(Queue::render).hooked = false;   // render::remove_callbacks() of the skeleton removes the frame-end callback
    for (Lane& l : g_lanes) {
        std::lock_guard<std::mutex> lock(l.m);
        l.stats.cancelled += l.tasks.size();
        l.tasks.clear();
    }
}

bool running(Queue q) { return lane(q).hooked.load(); }

}  // namespace sw::tasks
