// tasks.hpp - work for the game thread and the render thread, from any thread: bounded queues, one-shot and repeating tasks,
// cancellation, and counters for what was refused or too slow (todo D3, REPORT 3.232).
//
// Two queues:
//   game    runs at the entry of the application update 0x8dc720 (the main thread, once per frame, before the active state
//           updates - REPORT 3.118): change game objects here.
//   render  runs at the frame end (the swap 0x90740, GL context current - REPORT 3.111): GL calls here.
//
//   sw::tasks::start();                                             // hooks both places (call once, from sw_mod_start())
//   auto h = sw::tasks::post(sw::tasks::Queue::game, &fn, ctx);     // next frame
//   auto r = sw::tasks::every(sw::tasks::Queue::render, &draw, ctx, 60);   // every 60th frame until cancelled
//   sw::tasks::cancel(r);
//   sw::tasks::cancel_context(ctx);                                 // before ctx is freed: no task of it runs afterwards
//
// Rules: a task is a plain function `void fn(void* ctx)`; it runs on the queue's thread, so it must be short. The context must
// live until its tasks ran or were cancelled - cancel_context() returns only when none of its tasks is running. A queue holds
// 256 tasks; post() into a full queue returns an empty handle and counts a rejection (never blocks the caller). A task that
// takes longer than the queue's budget (default 2 ms) is counted as over budget (it is not stopped). sw::mod::sleep stays the
// way to wait on the mod's own thread. stop() (or the skeleton when the mod is unloaded) removes the hooks and drops what is
// queued. Without start() nothing runs; pump() runs a queue by hand (tests, tools).
#pragma once

#include <cstddef>
#include <cstdint>

namespace sw::tasks {

enum class Queue : int { game = 0, render = 1 };
using Fn = void (*)(void* ctx);

struct Handle {
    std::uint64_t id = 0;
    explicit operator bool() const { return id != 0; }
};

inline constexpr std::size_t kCapacity = 256;
inline constexpr std::uint32_t kRvaGameUpdate = 0x8dc720;

// Hooks the two places. True when at least one queue runs (on the dedicated server only the game queue can).
bool start();
void stop();
bool running(Queue q);

Handle post(Queue q, Fn fn, void* ctx, unsigned delay_frames = 0);
Handle every(Queue q, Fn fn, void* ctx, unsigned period_frames);
bool cancel(Handle h);
void cancel_context(void* ctx);

void set_budget_ms(Queue q, double ms);

struct Stats {
    std::uint64_t posted = 0, ran = 0, rejected = 0, over_budget = 0, cancelled = 0;
    std::size_t pending = 0;
    double slowest_ms = 0;
};
Stats stats(Queue q);

// Runs the due tasks of a queue now, on this thread (what the hooks call once per frame).
void pump(Queue q);

}  // namespace sw::tasks
