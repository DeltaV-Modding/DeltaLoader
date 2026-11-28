#include "sw/core/mod.hpp"
#include "sw/services/mod_status.hpp"
#include "sw/services/mod_store.hpp"
#include "sw/services/tasks.hpp"
#include "sw/services/services.hpp"
#include "sw/render/flags.hpp"
#include "sw/world/start_tiles.hpp"
#include "sw/world/tiles.hpp"
#include "sw/ui/ui.hpp"

#include <atomic>
#include <cstdio>
#include <exception>
#include <string>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

namespace sw::mod {

namespace {

std::atomic<bool> g_running{false};
std::atomic<bool> g_shut_down{false};
HANDLE g_stop_event = nullptr;
HANDLE g_thread = nullptr;
HMODULE g_module = nullptr;
const char* g_name = "mod";
std::atomic<bool> g_mapped{false};

// The mod said SW_MOD_ANY_GAME(): its DLL exports swmod_any_game.
bool any_game() {
    return g_module && GetProcAddress(g_module, "swmod_any_game") != nullptr;
}

std::string narrow(const std::wstring& text) {
    if (text.empty()) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()),
                                      nullptr, 0, nullptr, nullptr);
    std::string out(static_cast<std::size_t>(n > 0 ? n : 0), '\0');
    if (n > 0) {
        WideCharToMultiByte(CP_UTF8, 0, text.c_str(), static_cast<int>(text.size()), out.data(),
                            n, nullptr, nullptr);
    }
    return out;
}

DWORD WINAPI worker(void*) {
    console::open("Stormworks Mods");
    console::set_prefix(g_name);

    auto& runtime = Runtime::get();
    if (!runtime.attach(true, true)) {
        const auto st = runtime.status();
        if (!any_game()) {
            log("NOT STARTED: the game does not match the mapping.");
            log("  File: %s", narrow(st.image_path).c_str());
            log("  SHA-256: %s, Signatures %zu/%zu", st.hash_ok ? "OK" : "MISMATCH",
                st.signature_matches, st.signature_total);
            log("  Reason: %s", st.error.c_str());
            mod_status::set(mod_status::Level::blocked, "not started: the game does not match the mapping");
            return 0;
        }
        log("loaded WITHOUT the mapping: this game build is not %.*s build %.*s, the mod says SW_MOD_ANY_GAME()",
            static_cast<int>(map::kVersion.size()), map::kVersion.data(),
            static_cast<int>(map::kBuildId.size()), map::kBuildId.data());
    } else {
        g_mapped.store(true);
        log("loaded (game at 0x%llx, mapping %.*s build %.*s)",
            static_cast<unsigned long long>(runtime.base()),
            static_cast<int>(map::kVersion.size()), map::kVersion.data(),
            static_cast<int>(map::kBuildId.size()), map::kBuildId.data());
    }

    g_running.store(true);
    if (mod_status::snapshot().level == static_cast<std::int32_t>(mod_status::Level::unknown))
        mod_status::set(mod_status::Level::ok, g_mapped.load() ? "running" : "running without the mapping (SW_MOD_ANY_GAME)");
    try {
        sw_mod_start();
    } catch (const std::exception& e) {
        log("ERROR in sw_mod_start(): %s", e.what());
        mod_status::set(mod_status::Level::blocked, "stopped by an error: %s", e.what());
    } catch (...) {
        log("ERROR in sw_mod_start(): unknown exception");
        mod_status::set(mod_status::Level::blocked, "stopped by an unknown error");
    }
    return 0;
}

}  // namespace

bool running() { return g_running.load() && !g_shut_down.load(); }

bool sleep(unsigned ms) {
    if (!running()) return false;
    if (!g_stop_event) {
        Sleep(ms);
        return running();
    }
    return WaitForSingleObject(g_stop_event, ms) == WAIT_TIMEOUT && running();
}

Runtime& rt() { return Runtime::get(); }

const char* name() { return g_name; }

bool mapped() { return g_mapped.load(); }

void log(const char* format, ...) {
    va_list args;
    va_start(args, format);
    va_list copy;
    va_copy(copy, args);
    const int n = std::vsnprintf(nullptr, 0, format, copy);
    va_end(copy);
    std::string text(static_cast<std::size_t>(n > 0 ? n : 0), '\0');
    if (n > 0) std::vsnprintf(text.data(), text.size() + 1, format, args);
    va_end(args);
    console::print("%s\n", text.c_str());
}

namespace detail {

int dll_main(void* module, unsigned long reason, const char* name) {
    if (reason == DLL_PROCESS_ATTACH) {
        g_name = name;
        g_module = static_cast<HMODULE>(module);
        DisableThreadLibraryCalls(static_cast<HMODULE>(module));
        g_stop_event = CreateEventW(nullptr, TRUE, FALSE, nullptr);
        g_thread = CreateThread(nullptr, 0, &worker, nullptr, 0, nullptr);
    } else if (reason == DLL_PROCESS_DETACH) {
        // If swmod_shutdown() was called before, everything is already done.
        // Otherwise (game exit or FreeLibrary without shutdown) remove the
        // hooks at least - without waiting for threads, that would be a
        // deadlock under the loader lock.
        if (!g_shut_down.load()) {
            g_shut_down.store(true);
            Hook::remove_all(200);
        }
    }
    return TRUE;
}

// Called by swinject via its own thread in the game - not under the loader
// lock, therefore waiting is allowed here.
unsigned long shutdown() {
    if (g_shut_down.exchange(true)) return 0;
    if (g_stop_event) SetEvent(g_stop_event);
    unsigned long result = 0;
    if (g_thread) {
        if (WaitForSingleObject(g_thread, 5000) != WAIT_OBJECT_0) {
            log("WARNING: sw_mod_start() does not end (5 s) - does the loop check sw::mod::sleep()?");
            result = 2;
        }
    }
    if (g_running.load()) {
        try {
            sw_mod_stop();
        } catch (...) {
            log("ERROR in sw_mod_stop()");
        }
    }
    tasks::stop();
    services::withdraw_all();
    mod_store::shutdown();
    flags::clear();
    start_tiles::clear();
    tiles::clear();
    ui::main_menu::clear();   // release the callbacks of the menu elements
    const std::size_t hooks = Hook::remove_all(2000);
    if (!Hook::idle()) {
        log("WARNING: a callback is still running - unloading would be unsafe.");
        result = 3;
    }
    Instances::clear();
    g_running.store(false);
    log("unloaded (%zu hooks removed)", hooks);
    return result;
}

}  // namespace detail

}  // namespace sw::mod
