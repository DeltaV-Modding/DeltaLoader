// services.cpp - dependencies between mods and services (todo D4, REPORT 3.232). See sw/services.hpp.

#include "sw/services/services.hpp"

#include "sw/services/mod_status.hpp"

#include <windows.h>
#include <psapi.h>

#include <algorithm>
#include <cstring>
#include <iterator>
#include <mutex>
#include <string>

#pragma comment(lib, "psapi.lib")

namespace sw::services {

namespace {

struct Entry {
    char name[48];
    std::uint32_t version;
    const void* table;
};

std::mutex g_mutex;
Entry g_entries[kMaxServices] = {};
unsigned g_count = 0;

using ServiceFn = const void* (*)(const char*, unsigned, unsigned*);
using NameFn = const char* (*)();

template <class Fn>
void each_module(Fn fn) {
    HMODULE modules[1024];
    DWORD needed = 0;
    if (!EnumProcessModules(GetCurrentProcess(), modules, sizeof(modules), &needed)) return;
    const std::size_t count = (std::min)(static_cast<std::size_t>(needed / sizeof(HMODULE)), std::size(modules));
    for (std::size_t i = 0; i < count; ++i)
        if (fn(modules[i])) return;
}

const void* call_service(ServiceFn fn, const char* name, unsigned min_version, unsigned* version) {
    __try {
        return fn(name, min_version, version);
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return nullptr;
    }
}

bool wait_for(unsigned timeout_ms, bool (*done)(const void*), const void* ctx) {
    const ULONGLONG until = GetTickCount64() + timeout_ms;
    for (;;) {
        if (done(ctx)) return true;
        if (GetTickCount64() >= until) return false;
        Sleep(100);
    }
}

}  // namespace

bool provide(const char* name, std::uint32_t version, const void* table) {
    if (!name || !*name || std::strlen(name) > 47 || !table) return false;
    std::lock_guard<std::mutex> lock(g_mutex);
    for (unsigned i = 0; i < g_count; ++i)
        if (std::strcmp(g_entries[i].name, name) == 0) {
            g_entries[i].version = version;
            g_entries[i].table = table;
            return true;
        }
    if (g_count >= kMaxServices) return false;
    auto& e = g_entries[g_count++];
    strncpy_s(e.name, sizeof(e.name), name, _TRUNCATE);
    e.version = version;
    e.table = table;
    return true;
}

void withdraw(const char* name) {
    if (!name) return;
    std::lock_guard<std::mutex> lock(g_mutex);
    for (unsigned i = 0; i < g_count; ++i)
        if (std::strcmp(g_entries[i].name, name) == 0) {
            g_entries[i] = g_entries[--g_count];
            return;
        }
}

void withdraw_all() {
    std::lock_guard<std::mutex> lock(g_mutex);
    g_count = 0;
}

namespace detail {

const void* export_service(const char* name, unsigned min_version, unsigned* version) {
    if (!name) return nullptr;
    std::lock_guard<std::mutex> lock(g_mutex);
    for (unsigned i = 0; i < g_count; ++i)
        if (std::strcmp(g_entries[i].name, name) == 0 && g_entries[i].version >= min_version) {
            if (version) *version = g_entries[i].version;
            return g_entries[i].table;
        }
    return nullptr;
}

}  // namespace detail

const void* get(const char* name, std::uint32_t min_version, std::uint32_t* version) {
    const void* found = nullptr;
    each_module([&](HMODULE m) {
        auto fn = reinterpret_cast<ServiceFn>(GetProcAddress(m, "swmod_service"));
        if (!fn) return false;
        unsigned v = 0;
        found = call_service(fn, name, min_version, &v);
        if (found && version) *version = v;
        return found != nullptr;
    });
    return found;
}

bool alive(const char* name, const void* table) { return table && get(name, 0) == table; }

bool loaded(const char* mod) {
    bool hit = false;
    each_module([&](HMODULE m) {
        auto fn = reinterpret_cast<NameFn>(GetProcAddress(m, "swmod_name"));
        hit = fn && mod && _stricmp(fn(), mod) == 0;
        return hit;
    });
    return hit;
}

bool require(const char* mod, unsigned timeout_ms) {
    if (!mod) return false;
    const bool ok = wait_for(
        timeout_ms,
        [](const void* ctx) {
            const char* m = static_cast<const char*>(ctx);
            mod_status::Report r;
            if (mod_status::query(m, r)) return r.level != mod_status::Level::blocked;
            return loaded(m);   // a mod without a status export (an older SDK) counts when it is loaded
        },
        mod);
    if (!ok) mod_status::set(mod_status::Level::blocked, "needs the mod %s, which is not loaded or is blocked", mod);
    return ok;
}

bool require_service(const char* name, std::uint32_t min_version, unsigned timeout_ms, const void** table) {
    struct Ask {
        const char* name;
        std::uint32_t min;
        const void* got;
    } ask{name, min_version, nullptr};
    const bool ok = wait_for(
        timeout_ms,
        [](const void* ctx) {
            auto* a = const_cast<Ask*>(static_cast<const Ask*>(ctx));
            a->got = get(a->name, a->min);
            return a->got != nullptr;
        },
        &ask);
    if (table) *table = ask.got;
    if (!ok) mod_status::set(mod_status::Level::blocked, "needs the service %s version %u or newer", name ? name : "?", min_version);
    return ok;
}

}  // namespace sw::services
