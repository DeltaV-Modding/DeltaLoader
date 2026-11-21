// lights.cpp - the lamps drawn only where they can reach (REPORT 3.231). See sw/lights.hpp.

#include "sw/lights.hpp"

#include "sw/hook.hpp"
#include "sw/render.hpp"
#include "sw/runtime.hpp"

#include <windows.h>

#include <atomic>
#include <cstdint>
#include <cstring>
#include <mutex>

namespace sw::lights {

namespace {

constexpr unsigned kGlDepthTest = 0x0B71;
constexpr unsigned kGlDepthFunc = 0x0B74;
constexpr unsigned kGlGequal = 0x0206;

using IsEnabledFn = unsigned char(WINAPI*)(unsigned);
using CapFn = void(WINAPI*)(unsigned);
using DepthFuncFn = void(WINAPI*)(unsigned);
using GetIntegervFn = void(WINAPI*)(unsigned, int*);

IsEnabledFn g_is_enabled = nullptr;
CapFn g_enable = nullptr, g_disable = nullptr;
DepthFuncFn g_depth_func = nullptr;
GetIntegervFn g_get_integerv = nullptr;

using DrawFn = void (*)(void*, void*, void*, void*, void*, void*);
DrawFn g_omni = nullptr, g_spot = nullptr;
void* g_omni_target = nullptr;
void* g_spot_target = nullptr;

std::atomic<bool> g_bounds{true};
std::atomic<std::uint64_t> g_count_omni{0}, g_count_spot{0}, g_count_bounded{0};
int g_lamps_frame[kPasses] = {};   // lamps drawn this frame, per pass (render thread)

// One light: when the loop switched the depth test off (camera inside the sphere), draw with GL_GEQUAL instead.
void draw(DrawFn original, void* a, void* b, void* c, void* d, void* e, void* f) {
    if (g_bounds.load(std::memory_order_relaxed) && !g_is_enabled(kGlDepthTest)) {
        int previous = 0x0201;
        g_get_integerv(kGlDepthFunc, &previous);
        g_enable(kGlDepthTest);
        g_depth_func(kGlGequal);
        original(a, b, c, d, e, f);
        g_depth_func(static_cast<unsigned>(previous));
        g_disable(kGlDepthTest);
        g_count_bounded.fetch_add(1, std::memory_order_relaxed);
        return;
    }
    original(a, b, c, d, e, f);
}

// six pointer-sized arguments are passed through unchanged (the fifth and sixth are the caller's stack slots)
void omni_detour(void* a, void* b, void* c, void* d, void* e, void* f) {
    g_count_omni.fetch_add(1, std::memory_order_relaxed);
    ++g_lamps_frame[0];
    draw(g_omni, a, b, c, d, e, f);
}
void spot_detour(void* a, void* b, void* c, void* d, void* e, void* f) {
    g_count_spot.fetch_add(1, std::memory_order_relaxed);
    ++g_lamps_frame[1];
    draw(g_spot, a, b, c, d, e, f);
}

bool bytes_match(const void* at) {
    unsigned char got[sizeof(kDrawPrologue)] = {};
    __try {
        std::memcpy(got, at, sizeof(got));
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
    return std::memcmp(got, kDrawPrologue, sizeof(got)) == 0;
}

}  // namespace

// ---- the four passes: GPU time, lamps per frame, a budget for the light volumes (REPORT 3.231a) ----
namespace {

constexpr unsigned kGlTimestamp = 0x8E28;
constexpr unsigned kGlQueryResult = 0x8866;
constexpr unsigned kGlQueryResultAvailable = 0x8867;
constexpr int kRing = 4;          // frames in flight; a result is read 3 frames after it was recorded
constexpr int kPerPass = 4;       // begin / end pairs per pass and frame (omni and omni volume run twice)

using GenQueriesFn = void(WINAPI*)(int, unsigned*);
using QueryCounterFn = void(WINAPI*)(unsigned, unsigned);
using GetQueryObjectivFn = void(WINAPI*)(unsigned, unsigned, int*);
using GetQueryObjectui64vFn = void(WINAPI*)(unsigned, unsigned, unsigned long long*);
GenQueriesFn g_gen_queries = nullptr;
QueryCounterFn g_query_counter = nullptr;
GetQueryObjectivFn g_query_iv = nullptr;
GetQueryObjectui64vFn g_query_u64 = nullptr;

struct FrameSlot {
    unsigned q[kPasses][kPerPass][2] = {};
    int used[kPasses] = {};
    bool recorded = false;
};
FrameSlot g_slots[kRing];
bool g_queries_made = false;
int g_frame = 0;
int g_open = -1;             // the pass whose begin ran and whose end has not
std::atomic<int> g_budget{-1};
std::atomic<bool> g_timing{false};
int g_volume_drawn = 0;      // this frame (render thread only)

std::mutex g_acc_mutex;
double g_acc_ms[kPasses] = {}, g_acc_lamps[kPasses] = {}, g_acc_skipped[kPasses] = {}, g_acc_frames = 0;
int g_skipped_frame[kPasses] = {};

bool queries_ready() {
    if (g_queries_made) return true;
    if (!g_gen_queries || !g_query_counter || !g_query_iv || !g_query_u64) return false;
    for (auto& s : g_slots)
        for (auto& p : s.q)
            for (auto& pair : p) g_gen_queries(2, pair);
    g_queries_made = true;
    return true;
}

void on_begin(void*, void* user) {
    const int pass = static_cast<int>(reinterpret_cast<std::intptr_t>(user));
    g_open = pass;
    if (!g_timing.load(std::memory_order_relaxed) || !queries_ready()) return;
    FrameSlot& s = g_slots[g_frame % kRing];
    if (s.used[pass] >= kPerPass) return;
    g_query_counter(s.q[pass][s.used[pass]][0], kGlTimestamp);
}

void on_end(void*, void*) {
    if (g_open < 0) return;
    const int pass = g_open;
    g_open = -1;
    if (!g_timing.load(std::memory_order_relaxed) || !g_queries_made) return;
    FrameSlot& s = g_slots[g_frame % kRing];
    if (s.used[pass] >= kPerPass) return;
    g_query_counter(s.q[pass][s.used[pass]][1], kGlTimestamp);
    ++s.used[pass];
    s.recorded = true;
}

// A light volume: skipped when this frame's budget is spent.
bool volume_budget(void*, void* user, std::uint64_t*) {
    const int pass = static_cast<int>(reinterpret_cast<std::intptr_t>(user));
    const int budget = g_budget.load(std::memory_order_relaxed);
    if (budget < 0 || g_volume_drawn < budget) {
        ++g_volume_drawn;
        ++g_lamps_frame[pass];
        return false;
    }
    ++g_skipped_frame[pass];
    return true;
}

void on_frame_end(void*, void*) {
    g_volume_drawn = 0;
    g_open = -1;
    double ms[kPasses] = {};
    bool have = false;
    // the slot written 3 frames ago: the next one in the ring
    FrameSlot& old = g_slots[(g_frame + 1) % kRing];
    if (old.recorded && g_queries_made) {
        have = true;
        for (int p = 0; p < kPasses && have; ++p)
            for (int i = 0; i < old.used[p]; ++i) {
                int ready = 0;
                g_query_iv(old.q[p][i][1], kGlQueryResultAvailable, &ready);
                if (!ready) {
                    have = false;
                    break;
                }
                unsigned long long t0 = 0, t1 = 0;
                g_query_u64(old.q[p][i][0], kGlQueryResult, &t0);
                g_query_u64(old.q[p][i][1], kGlQueryResult, &t1);
                if (t1 > t0) ms[p] += static_cast<double>(t1 - t0) / 1e6;
            }
    }
    {
        std::lock_guard<std::mutex> lock(g_acc_mutex);
        g_acc_frames += 1;
        for (int p = 0; p < kPasses; ++p) {
            if (have) g_acc_ms[p] += ms[p];
            g_acc_lamps[p] += g_lamps_frame[p];
            g_acc_skipped[p] += g_skipped_frame[p];
            g_lamps_frame[p] = g_skipped_frame[p] = 0;
        }
    }
    for (auto& u : old.used) u = 0;
    old.recorded = false;
    ++g_frame;
}

bool g_passes_hooked = false;

}  // namespace

const char* pass_name(Pass p) {
    switch (p) {
        case Pass::omni: return "omni";
        case Pass::spot: return "spot";
        case Pass::omni_volume: return "omni volume";
        case Pass::spot_volume: return "spot volume";
    }
    return "?";
}

void take_timing(PassTiming out[kPasses], double& frames) {
    std::lock_guard<std::mutex> lock(g_acc_mutex);
    frames = g_acc_frames;
    const double f = g_acc_frames > 0 ? g_acc_frames : 1;
    for (int p = 0; p < kPasses; ++p) {
        out[p].gpu_ms = g_acc_ms[p] / f;
        out[p].lamps = g_acc_lamps[p] / f;
        out[p].skipped = g_acc_skipped[p] / f;
        g_acc_ms[p] = g_acc_lamps[p] = g_acc_skipped[p] = 0;
    }
    g_acc_frames = 0;
}

void set_volume_budget(int budget) { g_budget = budget; }

namespace {

// The begin / end / per-lamp hooks and the budget; the bytes of every place are checked first.
bool install_passes(const Config& config, std::string& error) {
    auto& rt = Runtime::get();
    static const unsigned char kBeginA[] = {0x40, 0x53, 0x55, 0x56, 0x57, 0x41};
    static const unsigned char kEnd[] = {0x48, 0x89, 0x5c, 0x24, 0x08, 0x57, 0x48, 0x83, 0xec, 0x20};
    for (int p = 0; p < kPasses; ++p) {
        const auto* b = static_cast<const unsigned char*>(rt.at_rva(kRvaBegin[p]));
        const auto* l = static_cast<const unsigned char*>(rt.at_rva(kRvaLamp[p]));
        const bool begin_ok = b && (p == 3 ? std::memcmp(b, kDrawPrologue, 15) == 0 : std::memcmp(b, kBeginA, sizeof(kBeginA)) == 0);
        if (!begin_ok || !l || std::memcmp(l, kDrawPrologue, 15) != 0) {
            error = "a light pass of renderer_draw_frame is not where this build has it";
            return false;
        }
    }
    const auto* e = static_cast<const unsigned char*>(rt.at_rva(kRvaPassEnd));
    if (!e || std::memcmp(e, kEnd, sizeof(kEnd)) != 0) {
        error = "the end of a light pass (0x678e60) differs";
        return false;
    }
    for (int p = 0; p < kPasses; ++p) {
        void* user = reinterpret_cast<void*>(static_cast<std::intptr_t>(p));
        if (rt.hook_rva(kRvaBegin[p], &on_begin, user, error) != HookStatus::ok) return false;
        if (p >= 2) {   // omni and spot lamps are counted in their detours, the volumes in the budget
            if (Hook::install_replace(const_cast<void*>(rt.at_rva(kRvaLamp[p])), &volume_budget, user, error) != HookStatus::ok)
                return false;
        }
    }
    if (rt.hook_rva(kRvaPassEnd, &on_end, nullptr, error) != HookStatus::ok) return false;
    if (!render::watch() || !render::on_frame_end(&on_frame_end, nullptr)) {
        error = "the frame end could not be watched";
        return false;
    }
    g_gen_queries = reinterpret_cast<GenQueriesFn>(render::gl_function("glGenQueries"));
    g_query_counter = reinterpret_cast<QueryCounterFn>(render::gl_function("glQueryCounter"));
    g_query_iv = reinterpret_cast<GetQueryObjectivFn>(render::gl_function("glGetQueryObjectiv"));
    g_query_u64 = reinterpret_cast<GetQueryObjectui64vFn>(render::gl_function("glGetQueryObjectui64v"));
    g_timing = config.gpu_timing && g_gen_queries && g_query_counter && g_query_iv && g_query_u64;
    g_budget = config.volume_budget;
    g_passes_hooked = true;
    return true;
}

}  // namespace

bool install(const Config& config, std::string& error) {
    if (g_omni_target) return true;
    g_bounds = config.depth_bounds;
    HMODULE gl = GetModuleHandleW(L"opengl32.dll");
    if (!gl) {
        error = "opengl32.dll is not loaded";
        return false;
    }
    g_is_enabled = reinterpret_cast<IsEnabledFn>(GetProcAddress(gl, "glIsEnabled"));
    g_enable = reinterpret_cast<CapFn>(GetProcAddress(gl, "glEnable"));
    g_disable = reinterpret_cast<CapFn>(GetProcAddress(gl, "glDisable"));
    g_depth_func = reinterpret_cast<DepthFuncFn>(GetProcAddress(gl, "glDepthFunc"));
    g_get_integerv = reinterpret_cast<GetIntegervFn>(GetProcAddress(gl, "glGetIntegerv"));
    if (!g_is_enabled || !g_enable || !g_disable || !g_depth_func || !g_get_integerv) {
        error = "an OpenGL 1.1 function is missing in opengl32.dll";
        return false;
    }
    auto& rt = Runtime::get();
    if (!rt.attached() && !rt.attach()) {
        error = "the game does not match the mapping";
        return false;
    }
    void* omni = const_cast<void*>(rt.at_rva(kRvaDrawOmni));
    void* spot = const_cast<void*>(rt.at_rva(kRvaDrawSpot));
    if (!omni || !spot || !bytes_match(omni) || !bytes_match(spot)) {
        error = "the light draw functions 0x688730 / 0x689ac0 are not where this build has them";
        return false;
    }
    void* original = nullptr;
    if (Hook::install_detour(omni, reinterpret_cast<void*>(&omni_detour), &original, error) != HookStatus::ok) return false;
    g_omni = reinterpret_cast<DrawFn>(original);
    g_omni_target = omni;
    if (Hook::install_detour(spot, reinterpret_cast<void*>(&spot_detour), &original, error) != HookStatus::ok) {
        uninstall();
        return false;
    }
    g_spot = reinterpret_cast<DrawFn>(original);
    g_spot_target = spot;
    std::string passes_error;
    if (!install_passes(config, passes_error)) error = "lamps depth-bounded; no pass timing / volume budget: " + passes_error;
    return true;
}

void uninstall() {
    std::string error;
    if (g_spot_target) Hook::remove_detour(g_spot_target, reinterpret_cast<void*>(&spot_detour), error);
    if (g_omni_target) Hook::remove_detour(g_omni_target, reinterpret_cast<void*>(&omni_detour), error);
    g_spot_target = g_omni_target = nullptr;
}

void set_depth_bounds(bool on) { g_bounds = on; }

Stats stats() {
    Stats s;
    s.omni = g_count_omni;
    s.spot = g_count_spot;
    s.bounded = g_count_bounded;
    return s;
}

}  // namespace sw::lights
