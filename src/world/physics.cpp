#include "sw/world/physics.hpp"

#include "sw/core/hook.hpp"
#include "sw/core/runtime.hpp"

#include <windows.h>

#include <atomic>
#include <climits>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <string>

namespace sw::physics {

#if defined(_WIN64)

namespace {

std::atomic<std::uintptr_t> g_world{0};
std::atomic<std::uint64_t> g_steps{0};
std::atomic<long long> g_last_step{0};
std::atomic<bool> g_want_gravity{false};
std::atomic<double> g_gx{0}, g_gy{0}, g_gz{0};
std::atomic<int> g_want_iterations{0};   // 0 = none
bool g_watching = false;

// ---- the callbacks before the step (REPORT 3.154i) ------------------------------------
// A fixed table without a lock: the mod thread adds and removes, the physics thread copies
// the entries it sees. The user pointer is stored BEFORE the function, so a torn read can
// only see "function missing", never a function with the wrong user. A removed callback is
// never called after off_pre_step returns, because the removal waits for a running step to
// finish (g_in_step).
struct PreStep {
    std::atomic<PreStepFn> fn{nullptr};
    std::atomic<void*> user{nullptr};
};
constexpr int kMaxPreStep = 4;
PreStep g_pre_step[kMaxPreStep];
std::atomic<bool> g_in_step{false};

template <typename T>
bool read_at(std::uintptr_t address, T& value) {
    if (!address || !sw::Runtime::get().readable(reinterpret_cast<const void*>(address), sizeof(T))) return false;
    std::memcpy(&value, reinterpret_cast<const void*>(address), sizeof(T));
    return true;
}

long long now_ms() { return static_cast<long long>(GetTickCount64()); }

bool finite_small(double v) { return std::isfinite(v) && std::fabs(v) <= 1000.0; }

// On the physics thread, before the step runs.
void on_step(void* self, void*) {
    const auto world = reinterpret_cast<std::uintptr_t>(self);
    if (!is_world(world)) return;
    g_world.store(world, std::memory_order_relaxed);
    g_steps.fetch_add(1, std::memory_order_relaxed);
    g_last_step.store(now_ms(), std::memory_order_relaxed);

    if (g_want_gravity.load()) {
        Vec3 want{g_gx.load(), g_gy.load(), g_gz.load()};
        Vec3 have;
        if (read_at(world + kOffGravity, have) && (have.x != want.x || have.y != want.y || have.z != want.z)) {
            std::uintptr_t vtable = 0, fn = 0;
            if (read_at(world, vtable) && read_at(vtable + kSlotSetGravity * 8, fn) &&
                fn == reinterpret_cast<std::uintptr_t>(sw::Runtime::get().at_rva(kRvaSetGravity))) {
                alignas(16) double v[4] = {want.x, want.y, want.z, 0.0};
                reinterpret_cast<void (*)(void*, const double*)>(fn)(self, v);
            }
        }
    }
    const int it = g_want_iterations.load();
    if (it > 0) {
        int have = 0;
        if (read_at(world + kOffSolverIterations, have) && have != it)
            std::memcpy(reinterpret_cast<void*>(world + kOffSolverIterations), &it, sizeof(it));
    }

    // The callbacks of sw::physics::on_pre_step (the course of mods/mars writes the gravity fields of a body here).
    double dt = kGameFixedStep;
    if (!read_at(world + kOffFixedTimeStep, dt) || !(dt > 0.0) || dt > 0.5) dt = kGameFixedStep;
    g_in_step.store(true, std::memory_order_release);
    for (int i = 0; i < kMaxPreStep; ++i) {
        const PreStepFn fn = g_pre_step[i].fn.load(std::memory_order_acquire);
        if (fn) fn(world, dt, g_pre_step[i].user.load(std::memory_order_relaxed));
    }
    g_in_step.store(false, std::memory_order_release);
}

// The caller of stepSimulation (0x1a3bc0) as the game has it. The opcodes and the
// displacements are checked, so a build that differs is refused.
bool step_site_ok() {
    auto& rt = sw::Runtime::get();
    const auto* fn = static_cast<const std::uint8_t*>(rt.at_rva(kRvaPhysicsSceneStep));
    if (!fn || !rt.readable(fn, 0x40)) return false;
    auto i32 = [&](std::size_t at) {
        std::int32_t v;
        std::memcpy(&v, fn + at, 4);
        return v;
    };
    // movsd xmm3, [rip+d] at +0xf ; movsd xmm1, [rip+d] at +0x1a ; mov r8d, imm32 at +0x22
    const bool ops = fn[0xf] == 0xf2 && fn[0x10] == 0x0f && fn[0x11] == 0x10 && fn[0x12] == 0x1d &&
                     fn[0x1a] == 0xf2 && fn[0x1b] == 0x0f && fn[0x1c] == 0x10 && fn[0x1d] == 0x0d &&
                     fn[0x22] == 0x41 && fn[0x23] == 0xb8 && fn[0x35] == 0xff && fn[0x36] == 0x50 && fn[0x37] == 0x60;
    return ops && kRvaPhysicsSceneStep + 0x17 + i32(0x13) == kRvaConstFixedStep &&
           kRvaPhysicsSceneStep + 0x22 + i32(0x1e) == kRvaConstStepTime;
}

bool patch_double(std::uint32_t rva, double v) {
    return step_site_ok() && sw::Runtime::get().write_rva(rva, v);
}

bool patch_int(std::uint32_t rva, std::int32_t v) {
    return step_site_ok() && sw::Runtime::get().write_rva(rva, v);
}

// ---- the step of the world (REPORT 3.184) --------------------------------------------------
// The load of the fixed step in c_scene::update_thread_task: `75 08` (jne +8) then `f3 0f 10 05 d32`
// (movss xmm0, [rip + d32]). d reaches the game's float 1/60, or our own float once patched.
std::mutex g_world_mutex;
float* g_world_cell = nullptr;    // our float, within 2 GB of the code
bool g_world_patched = false;
std::int32_t g_world_disp = 0;    // the game's displacement

std::uint8_t* world_load() {
    auto& rt = sw::Runtime::get();
    auto* p = static_cast<std::uint8_t*>(const_cast<void*>(rt.at_rva(kRvaWorldStepLoad)));
    if (!p || !rt.readable(p - 2, 10)) return nullptr;
    if (p[-2] != 0x75 || p[-1] != 0x08 || p[0] != 0xf3 || p[1] != 0x0f || p[2] != 0x10 || p[3] != 0x05) return nullptr;
    const auto* m = static_cast<const std::uint8_t*>(rt.at_rva(kRvaWorldStepMaxSub));   // mov r8d, 1000 of the same function
    // the constant is the start of the instruction: 41 b8 e8 03 00 00. (Until 2026-11-21 this read m[-2] / m[-1], the bytes BEFORE
    // the instruction, so the check refused on every build and set_world_step never worked in a game.)
    if (!m || !rt.readable(m, 6) || m[0] != 0x41 || m[1] != 0xb8 || m[2] != 0xe8 || m[3] != 0x03 || m[4] != 0 || m[5] != 0) return nullptr;
    return p;
}

std::uintptr_t load_target(const std::uint8_t* p) {
    std::int32_t d = 0;
    std::memcpy(&d, p + 4, 4);
    return reinterpret_cast<std::uintptr_t>(p) + 8 + static_cast<std::intptr_t>(d);
}

float* alloc_near(std::uintptr_t code) {
    SYSTEM_INFO si{};
    GetSystemInfo(&si);
    const std::uintptr_t gran = si.dwAllocationGranularity ? si.dwAllocationGranularity : 0x10000;
    const std::uintptr_t base = sw::Runtime::get().base();
    for (std::uintptr_t at = base + 0x10000000; at < base + 0x60000000; at += gran * 16) {
        void* m = VirtualAlloc(reinterpret_cast<void*>(at), gran, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
        if (!m) continue;
        const auto diff = static_cast<long long>(reinterpret_cast<std::uintptr_t>(m)) - static_cast<long long>(code + 8);
        if (diff > INT32_MIN && diff < INT32_MAX) return static_cast<float*>(m);
        VirtualFree(m, 0, MEM_RELEASE);
    }
    return nullptr;
}

}  // namespace

bool set_world_step(double seconds) {
    if (!std::isfinite(seconds) || seconds < 1.0 / 2000 || seconds > 1.0 / 10) return false;
    std::lock_guard<std::mutex> lock(g_world_mutex);
    auto& rt = sw::Runtime::get();
    std::uint8_t* p = world_load();
    if (!p) return false;
    const std::uintptr_t game = rt.address(kRvaConstWorldStep);
    const std::uintptr_t now = load_target(p);
    if (!g_world_patched && now != game) return false;   // someone else changed the load: refuse
    if (g_world_patched && now != reinterpret_cast<std::uintptr_t>(g_world_cell)) return false;
    if (!g_world_cell) g_world_cell = alloc_near(reinterpret_cast<std::uintptr_t>(p));
    if (!g_world_cell) return false;
    const float v = static_cast<float>(seconds);
    std::memcpy(g_world_cell, &v, sizeof(v));
    if (g_world_patched) return true;
    std::memcpy(&g_world_disp, p + 4, 4);
    const std::int32_t d = static_cast<std::int32_t>(reinterpret_cast<std::intptr_t>(g_world_cell) - reinterpret_cast<std::intptr_t>(p + 8));
    if (!rt.write_bytes(p + 4, &d, sizeof(d))) return false;
    g_world_patched = true;
    return true;
}

bool world_step(double& out) {
    std::lock_guard<std::mutex> lock(g_world_mutex);
    const std::uint8_t* p = world_load();
    if (!p) return false;
    float v = 0;
    const std::uintptr_t at = load_target(p);
    if (!sw::Runtime::get().readable(reinterpret_cast<const void*>(at), sizeof(v))) return false;
    std::memcpy(&v, reinterpret_cast<const void*>(at), sizeof(v));
    out = v;
    return true;
}

bool restore_world_step() {
    std::lock_guard<std::mutex> lock(g_world_mutex);
    if (!g_world_patched) return true;
    std::uint8_t* p = world_load();
    if (!p || load_target(p) != reinterpret_cast<std::uintptr_t>(g_world_cell)) return false;
    if (!sw::Runtime::get().write_bytes(p + 4, &g_world_disp, sizeof(g_world_disp))) return false;
    g_world_patched = false;   // the float stays allocated: a thread may still be inside the old load
    return true;
}

bool set_fixed_time_step(double s) {
    return std::isfinite(s) && s >= 1.0 / 2000 && s <= 1.0 / 30 && patch_double(kRvaConstFixedStep, s);
}

bool set_step_time(double s) {
    return std::isfinite(s) && s >= 1.0 / 480 && s <= 1.0 / 10 && patch_double(kRvaConstStepTime, s);
}

bool set_max_sub_steps(int n) { return n >= 1 && n <= 100000 && patch_int(kRvaImmMaxSubSteps, n); }

bool step_time(double& out) { return step_site_ok() && sw::Runtime::get().read_rva(kRvaConstStepTime, out); }

bool max_sub_steps(int& out) {
    std::int32_t v = 0;
    if (!step_site_ok() || !sw::Runtime::get().read_rva(kRvaImmMaxSubSteps, v)) return false;
    out = v;
    return true;
}

bool restore_time_steps() {
    return patch_double(kRvaConstFixedStep, kGameFixedStep) && patch_double(kRvaConstStepTime, kGameStepTime) &&
           patch_int(kRvaImmMaxSubSteps, kGameMaxSubSteps);
}

bool is_world(std::uintptr_t address) {
    std::uintptr_t vtable = 0;
    if (!address || !read_at(address, vtable)) return false;
    auto& rt = sw::Runtime::get();
    return vtable == reinterpret_cast<std::uintptr_t>(rt.at_rva(kVtableDiscreteWorld)) ||
           vtable == reinterpret_cast<std::uintptr_t>(rt.at_rva(kVtableSoftRigidWorld));
}

bool watch() {
    if (g_watching) return true;
    std::string error;
    if (sw::Runtime::get().hook_rva(kRvaStepSimulation, &on_step, nullptr, error) != sw::HookStatus::ok) return false;
    g_watching = true;
    return true;
}

bool ready() { return g_world.load() != 0 && now_ms() - g_last_step.load() < 1000; }

bool gravity(Vec3& out) {
    if (!ready()) return false;
    return read_at(g_world.load() + kOffGravity, out);
}

bool set_gravity(const Vec3& v) {
    if (!g_watching || !finite_small(v.x) || !finite_small(v.y) || !finite_small(v.z)) return false;
    g_gx.store(v.x);
    g_gy.store(v.y);
    g_gz.store(v.z);
    g_want_gravity.store(true);
    return true;
}

bool solver_iterations(int& out) {
    if (!ready()) return false;
    return read_at(g_world.load() + kOffSolverIterations, out);
}

bool set_solver_iterations(int iterations) {
    if (!g_watching || iterations < 1 || iterations > 256) return false;
    g_want_iterations.store(iterations);
    return true;
}

bool fixed_time_step(double& out) {
    if (!ready()) return false;
    return read_at(g_world.load() + kOffFixedTimeStep, out);
}

bool local_time(double& out) {
    if (!ready()) return false;
    return read_at(g_world.load() + kOffLocalTime, out);
}

std::uint64_t steps() { return g_steps.load(); }

bool on_pre_step(PreStepFn fn, void* user) {
    if (!fn) return false;
    for (int i = 0; i < kMaxPreStep; ++i) {
        if (g_pre_step[i].fn.load() == fn && g_pre_step[i].user.load() == user) return true;   // already there
    }
    for (int i = 0; i < kMaxPreStep; ++i) {
        if (g_pre_step[i].fn.load()) continue;
        g_pre_step[i].user.store(user, std::memory_order_relaxed);   // the user first: see the struct
        g_pre_step[i].fn.store(fn, std::memory_order_release);
        return true;
    }
    return false;   // the table is full
}

void off_pre_step(PreStepFn fn, void* user) {
    if (!fn) return;
    for (int i = 0; i < kMaxPreStep; ++i) {
        if (g_pre_step[i].fn.load() != fn || g_pre_step[i].user.load() != user) continue;
        g_pre_step[i].fn.store(nullptr, std::memory_order_release);   // the function first: no new call
        g_pre_step[i].user.store(nullptr, std::memory_order_relaxed);
        // Wait for a step that may be inside the callback right now (it copied the entry first).
        for (int spin = 0; spin < 200 && g_in_step.load(std::memory_order_acquire); ++spin) Sleep(0);
        return;
    }
}

void clear_overrides() {
    g_want_gravity.store(false);
    g_want_iterations.store(0);
}

#else

bool is_world(std::uintptr_t) { return false; }
bool watch() { return false; }
bool ready() { return false; }
bool gravity(Vec3&) { return false; }
bool set_gravity(const Vec3&) { return false; }
bool solver_iterations(int&) { return false; }
bool set_solver_iterations(int) { return false; }
bool fixed_time_step(double&) { return false; }
bool local_time(double&) { return false; }
bool set_fixed_time_step(double) { return false; }
bool set_step_time(double) { return false; }
bool set_max_sub_steps(int) { return false; }
bool step_time(double&) { return false; }
bool max_sub_steps(int&) { return false; }
bool restore_time_steps() { return false; }
bool set_world_step(double) { return false; }
bool world_step(double&) { return false; }
bool restore_world_step() { return false; }
std::uint64_t steps() { return 0; }
void clear_overrides() {}
bool on_pre_step(PreStepFn, void*) { return false; }
void off_pre_step(PreStepFn, void*) {}

#endif

}  // namespace sw::physics
