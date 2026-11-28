// mod_status.cpp - the health of a mod (todo D1, REPORT 3.232). See sw/mod_status.hpp.

#include "sw/services/mod_status.hpp"

#include <windows.h>
#include <psapi.h>

#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <mutex>

#pragma comment(lib, "psapi.lib")

namespace sw::mod_status {

const char* level_name(Level level) {
    switch (level) {
        case Level::ok: return "ok";
        case Level::problem: return "problem";
        case Level::blocked: return "blocked";
        default: return "unknown";
    }
}

namespace {

std::mutex g_mutex;
Block g_block = [] {
    Block b{};
    b.size = sizeof(Block);
    b.version = kBlockVersion;
    b.level = static_cast<std::int32_t>(Level::unknown);
    return b;
}();

void copy_text(char* to, std::size_t cap, const char* text) {
    if (!text) text = "";
    std::snprintf(to, cap, "%s", text);
}

void format_into(char* to, std::size_t cap, const char* format, va_list args) {
    if (!format) {
        to[0] = '\0';
        return;
    }
    std::vsnprintf(to, cap, format, args);
}

int rank(Level l) { return l == Level::blocked ? 3 : l == Level::problem ? 2 : l == Level::ok ? 1 : 0; }

}  // namespace

void set(Level level, const char* format, ...) {
    std::lock_guard<std::mutex> lock(g_mutex);
    g_block.level = static_cast<std::int32_t>(level);
    va_list args;
    va_start(args, format);
    format_into(g_block.message, kMessage, format, args);
    va_end(args);
    ++g_block.serial;
}

void feature(const char* name, Level level, const char* format, ...) {
    if (!name || !*name) return;
    std::lock_guard<std::mutex> lock(g_mutex);
    BlockFeature* slot = nullptr;
    for (std::uint32_t i = 0; i < g_block.feature_count; ++i)
        if (std::strncmp(g_block.features[i].name, name, kName - 1) == 0) slot = &g_block.features[i];
    if (!slot) {
        if (g_block.feature_count >= kMaxFeatures) return;
        slot = &g_block.features[g_block.feature_count++];
        copy_text(slot->name, kName, name);
    }
    slot->level = static_cast<std::int32_t>(level);
    va_list args;
    va_start(args, format);
    format_into(slot->message, kMessage, format, args);
    va_end(args);
    ++g_block.serial;
}

void clear_features() {
    std::lock_guard<std::mutex> lock(g_mutex);
    g_block.feature_count = 0;
    ++g_block.serial;
}

Block snapshot() {
    std::lock_guard<std::mutex> lock(g_mutex);
    return g_block;
}

Level overall(const Block& block) {
    Level worst = static_cast<Level>(block.level);
    for (std::uint32_t i = 0; i < block.feature_count && i < kMaxFeatures; ++i) {
        const auto l = static_cast<Level>(block.features[i].level);
        if (rank(l) > rank(worst)) worst = l;
    }
    return worst;
}

namespace detail {

int export_status(void* out, unsigned size) {
    if (!out || size < offsetof(Block, features)) return 0;
    Block copy = snapshot();
    const unsigned n = (std::min)(size, static_cast<unsigned>(sizeof(Block)));
    copy.size = n;
    // a smaller (older) block gets only the features that fit
    const std::size_t room = n > offsetof(Block, features) ? (n - offsetof(Block, features)) / sizeof(BlockFeature) : 0;
    if (copy.feature_count > room) copy.feature_count = static_cast<std::uint32_t>(room);
    std::memcpy(out, &copy, n);
    return 1;
}

}  // namespace detail

namespace {
// a module's export, guarded (no C++ object in this function: __try)
bool call_export(ExportFn fn, Block* b) {
    __try {
        return fn(b, sizeof(Block)) != 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}
}  // namespace

bool read_export(ExportFn fn, Report& out) {
    if (!fn) return false;
    Block b{};
    b.size = sizeof(Block);
    if (!call_export(fn, &b)) return false;
    if (b.version != kBlockVersion) return false;
    b.message[kMessage - 1] = '\0';
    out.level = static_cast<Level>(b.level);
    out.worst = overall(b);
    out.message = b.message;
    out.serial = b.serial;
    out.features.clear();
    for (std::uint32_t i = 0; i < b.feature_count && i < kMaxFeatures; ++i) {
        b.features[i].name[kName - 1] = '\0';
        b.features[i].message[kMessage - 1] = '\0';
        out.features.push_back({b.features[i].name, b.features[i].message, static_cast<Level>(b.features[i].level)});
    }
    return true;
}

std::vector<Report> loaded() {
    std::vector<Report> out;
    HMODULE modules[1024];
    DWORD needed = 0;
    if (!EnumProcessModules(GetCurrentProcess(), modules, sizeof(modules), &needed)) return out;
    const std::size_t count = (std::min)(static_cast<std::size_t>(needed / sizeof(HMODULE)), std::size(modules));
    for (std::size_t i = 0; i < count; ++i) {
        auto fn = reinterpret_cast<ExportFn>(GetProcAddress(modules[i], "swmod_status"));
        if (!fn) continue;
        Report r;
        if (!read_export(fn, r)) continue;
        using NameFn = const char* (*)();
        if (auto name = reinterpret_cast<NameFn>(GetProcAddress(modules[i], "swmod_name"))) r.mod = name();
        char file[MAX_PATH] = {};
        GetModuleFileNameA(modules[i], file, MAX_PATH);
        r.dll = file;
        r.dll = r.dll.substr(r.dll.find_last_of("\\/") + 1);
        if (r.mod.empty()) r.mod = r.dll;
        out.push_back(std::move(r));
    }
    return out;
}

bool query(const char* mod, Report& out) {
    if (!mod) return false;
    for (auto& r : loaded())
        if (_stricmp(r.mod.c_str(), mod) == 0) {
            out = std::move(r);
            return true;
        }
    return false;
}

std::string line(const Report& r) {
    std::string s = r.mod + ": " + level_name(r.worst);
    if (!r.message.empty()) s += " - " + r.message;
    if (!r.features.empty()) {
        int problems = 0;
        for (const auto& f : r.features) problems += (f.level == Level::problem || f.level == Level::blocked) ? 1 : 0;
        s += " (" + std::to_string(r.features.size()) + " feature" + (r.features.size() == 1 ? "" : "s");
        if (problems) s += ", " + std::to_string(problems) + " not ok";
        s += ")";
    }
    return s;
}

}  // namespace sw::mod_status
