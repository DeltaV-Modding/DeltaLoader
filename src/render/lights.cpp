// lights.cpp - the lamps drawn only where they can reach (REPORT 3.231). See sw/lights.hpp.

#include "sw/render/lights.hpp"

#include "sw/core/hook.hpp"
#include "sw/render/render.hpp"
#include "sw/core/runtime.hpp"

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

constexpr unsigned kGlDepthWritemask = 0x0B72;
using DepthMaskFn = void(WINAPI*)(unsigned char);
using GetBooleanvFn = void(WINAPI*)(unsigned, unsigned char*);
DepthMaskFn g_depth_mask = nullptr;
GetBooleanvFn g_get_booleanv = nullptr;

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
// The depth MASK is switched off for that draw (2026-11-21, the white sky on the moon): OpenGL writes depth only while the test is
// enabled, so with the test off the game's mask did not matter - with our test on, a mask left on wrote the light volume's back
// faces into the scene depth, and what is drawn after the lights against that depth (the sky in space) went missing there.
void draw(DrawFn original, void* a, void* b, void* c, void* d, void* e, void* f) {
    if (g_bounds.load(std::memory_order_relaxed) && !g_is_enabled(kGlDepthTest)) {
        int previous = 0x0201;
        g_get_integerv(kGlDepthFunc, &previous);
        unsigned char mask = 1;
        if (g_get_booleanv) g_get_booleanv(kGlDepthWritemask, &mask);
        if (mask && g_depth_mask) g_depth_mask(0);
        g_enable(kGlDepthTest);
        g_depth_func(kGlGequal);
        original(a, b, c, d, e, f);
        g_depth_func(static_cast<unsigned>(previous));
        g_disable(kGlDepthTest);
        if (mask && g_depth_mask) g_depth_mask(1);
        g_count_bounded.fetch_add(1, std::memory_order_relaxed);
        return;
    }
    original(a, b, c, d, e, f);
}

// six pointer-sized arguments are passed through unchanged (the fifth and sixth are the caller's stack slots)
void omni_detour(void* a, void* b, void* c, void* d, void* e, void* f) {
    g_count_omni.fetch_add(1, std::memory_order_relaxed);
    ++g_lamps_frame[0];
    // REPORT 3.259: inside an omni pass with tiles the lamp is only recorded (d = float3 position, e = the light record)
    if (tiles_recording() && tiles_record(static_cast<const float*>(d), static_cast<const std::uint8_t*>(e))) return;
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
    if (pass == 0) tiles_begin();
    if (!g_timing.load(std::memory_order_relaxed) || !queries_ready()) return;
    FrameSlot& s = g_slots[g_frame % kRing];
    if (s.used[pass] >= kPerPass) return;
    g_query_counter(s.q[pass][s.used[pass]][0], kGlTimestamp);
}

void on_end(void*, void*) {
    if (g_open < 0) return;
    const int pass = g_open;
    g_open = -1;
    if (pass == 0) tiles_flush();   // REPORT 3.259: the recorded omni lamps in one pass, before the game ends the shader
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

// ---- the ray-march steps of the spot light volumes (REPORT 3.235) ----
namespace {
std::uint8_t* g_steps_stub = nullptr;   // near the image: code, then two int slots (+0x40 the game's value, +0x44 the cap)
std::uint8_t* g_steps_site = nullptr;
bool g_steps_patched = false;

std::uint8_t* alloc_near(std::uintptr_t around) {
    SYSTEM_INFO si{};
    GetSystemInfo(&si);
    const std::uintptr_t step = si.dwAllocationGranularity ? si.dwAllocationGranularity : 0x10000;
    for (std::uintptr_t off = 0x10000000; off < 0x60000000; off += step * 16) {
        void* p = VirtualAlloc(reinterpret_cast<void*>((around + off) & ~(step - 1)), 4096, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE);
        if (p) return static_cast<std::uint8_t*>(p);
    }
    return nullptr;
}

void put_rel(std::uint8_t* at, const std::uint8_t* next, const std::uint8_t* target) {
    const std::int32_t rel = static_cast<std::int32_t>(target - next);
    std::memcpy(at, &rel, 4);
}

bool patch_steps() {
    if (g_steps_patched) return true;
    auto& rt = Runtime::get();
    g_steps_site = static_cast<std::uint8_t*>(const_cast<void*>(rt.at_rva(kRvaVolumeStepsRead)));
    if (!g_steps_site || !rt.readable(g_steps_site, 12) || std::memcmp(g_steps_site, kVolumeStepsRead, 12) != 0) return false;
    if (!g_steps_stub) g_steps_stub = alloc_near(reinterpret_cast<std::uintptr_t>(g_steps_site));
    if (!g_steps_stub) return false;
    std::uint8_t* s = g_steps_stub;
    std::uint8_t* game = g_steps_stub + 0x40;
    std::uint8_t* cap = g_steps_stub + 0x44;
    std::size_t n = 0;
    const std::uint8_t load[8] = {0x41, 0x8b, 0x84, 0x24, 0xe8, 0x00, 0x00, 0x00};   // mov eax, [r12 + 0xe8]
    std::memcpy(s + n, load, 8);
    n += 8;
    s[n++] = 0x89, s[n++] = 0x05;   // mov [rip + game], eax
    put_rel(s + n, s + n + 4, game);
    n += 4;
    s[n++] = 0x3b, s[n++] = 0x05;   // cmp eax, [rip + cap]
    put_rel(s + n, s + n + 4, cap);
    n += 4;
    s[n++] = 0x7e, s[n++] = 0x06;   // jle +6
    s[n++] = 0x8b, s[n++] = 0x05;   // mov eax, [rip + cap]
    put_rel(s + n, s + n + 4, cap);
    n += 4;
    const std::uint8_t store[4] = {0x89, 0x44, 0x24, 0x38};   // mov [rsp + 0x38], eax
    std::memcpy(s + n, store, 4);
    n += 4;
    s[n++] = 0xe9;   // jmp back after the 12 bytes
    put_rel(s + n, s + n + 4, g_steps_site + 12);
    const std::int32_t minus_one = -1, all = 0x7fffffff;
    std::memcpy(game, &minus_one, 4);
    std::memcpy(cap, &all, 4);
    FlushInstructionCache(GetCurrentProcess(), s, 0x48);
    // the jump first (a thread past it still runs the original store), then the rest as nops
    std::uint8_t jmp[5] = {0xe9};
    put_rel(jmp + 1, g_steps_site + 5, s);
    const std::uint8_t nops[7] = {0x0f, 0x1f, 0x80, 0x00, 0x00, 0x00, 0x00};   // one 7-byte nop
    if (!rt.write_bytes(g_steps_site, jmp, 5)) return false;
    rt.write_bytes(g_steps_site + 5, nops, 7);
    g_steps_patched = true;
    return true;
}
}  // namespace

bool set_volume_steps(int cap) {
    if (!patch_steps()) return false;
    const std::int32_t v = cap <= 0 ? 0x7fffffff : cap;
    reinterpret_cast<std::atomic<std::int32_t>*>(g_steps_stub + 0x44)->store(v);
    return true;
}

int game_volume_steps() {
    if (!g_steps_stub) return -1;
    return reinterpret_cast<std::atomic<std::int32_t>*>(g_steps_stub + 0x40)->load();
}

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
        // the omni and spot lamp functions (p 0, 1) were checked and detoured by install() before this runs: their first bytes are
        // our jump now. Comparing them again refused every game (2026-11-21, the first game test of 3.231a).
        const bool lamp_ok = l && (p < 2 || std::memcmp(l, kDrawPrologue, 15) == 0);
        if (!begin_ok || !lamp_ok) {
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
    set_tiled(config.tiled);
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
    g_depth_mask = reinterpret_cast<DepthMaskFn>(GetProcAddress(gl, "glDepthMask"));
    g_get_booleanv = reinterpret_cast<GetBooleanvFn>(GetProcAddress(gl, "glGetBooleanv"));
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
    if (!set_volume_steps(config.volume_steps)) {
        if (!error.empty()) error += "; ";
        error += "the volume step setting is not read where this build reads it (0x6dcfe7)";
    }
    return true;
}

void uninstall() {
    std::string error;
    if (g_spot_target) Hook::remove_detour(g_spot_target, reinterpret_cast<void*>(&spot_detour), error);
    if (g_omni_target) Hook::remove_detour(g_omni_target, reinterpret_cast<void*>(&omni_detour), error);
    g_spot_target = g_omni_target = nullptr;
    if (g_steps_patched && g_steps_site) {   // the stub stays: a thread may still be in it
        Runtime::get().write_bytes(g_steps_site, kVolumeStepsRead, 12);
        g_steps_patched = false;
    }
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
