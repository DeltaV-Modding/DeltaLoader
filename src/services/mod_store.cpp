// mod_store.cpp - settings and files of a mod (todo D2, REPORT 3.232). See sw/mod_store.hpp.

#include "sw/services/mod_store.hpp"

#include <windows.h>

#include <algorithm>
#include <cctype>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <fstream>
#include <sstream>
#include <thread>

namespace sw::mod_store {

namespace {

std::mutex g_path_mutex;
std::string g_mod;
std::filesystem::path g_root;

std::string module_mod_name() {
    // swmod_name() of the module that holds this code (each mod has its own copy of the library)
    HMODULE self = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       reinterpret_cast<LPCWSTR>(&module_mod_name), &self);
    using NameFn = const char* (*)();
    if (self)
        if (auto fn = reinterpret_cast<NameFn>(GetProcAddress(self, "swmod_name"))) return fn();
    return "mod";
}

std::filesystem::path default_root() {
    wchar_t exe[MAX_PATH] = {};
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    std::filesystem::path p(exe);
    auto name = p.filename().wstring();
    for (auto& c : name) c = static_cast<wchar_t>(towlower(c));
    if (name == L"server64.exe") return p.parent_path() / L"deltaloader" / L"mods";
    return p.parent_path() / L"mods";
}

std::string trim(std::string s) {
    while (!s.empty() && std::isspace(static_cast<unsigned char>(s.back()))) s.pop_back();
    std::size_t a = 0;
    while (a < s.size() && std::isspace(static_cast<unsigned char>(s[a]))) ++a;
    return s.substr(a);
}

// ---- the writer thread ----
struct Writer {
    std::mutex m;
    std::condition_variable cv, idle;
    std::deque<std::pair<std::filesystem::path, std::string>> queue;
    bool busy = false;
    bool stop = false;
    std::thread thread;
};
Writer& writer() {
    static Writer* w = new Writer();   // never destroyed: shutdown() ends the thread before the DLL goes
    return *w;
}
void writer_loop() {
    Writer& w = writer();
    for (;;) {
        std::pair<std::filesystem::path, std::string> job;
        {
            std::unique_lock<std::mutex> lock(w.m);
            w.cv.wait(lock, [&] { return !w.queue.empty() || w.stop; });
            if (w.queue.empty()) return;   // stop, and everything is written
            job = std::move(w.queue.front());
            w.queue.pop_front();
            w.busy = true;
        }
        std::string error;
        write_atomic(job.first, job.second, error);
        {
            std::lock_guard<std::mutex> lock(w.m);
            w.busy = false;
            if (w.queue.empty()) w.idle.notify_all();
        }
    }
}

}  // namespace

void set_mod(const std::string& name) {
    std::lock_guard<std::mutex> lock(g_path_mutex);
    g_mod = name;
}
void set_root(const std::filesystem::path& root) {
    std::lock_guard<std::mutex> lock(g_path_mutex);
    g_root = root;
}

std::filesystem::path folder() {
    std::filesystem::path root;
    std::string mod;
    {
        std::lock_guard<std::mutex> lock(g_path_mutex);
        root = g_root.empty() ? default_root() : g_root;
        mod = g_mod.empty() ? module_mod_name() : g_mod;
    }
    auto dir = root / std::filesystem::u8path(mod);
    std::error_code ec;
    std::filesystem::create_directories(dir, ec);
    return dir;
}

bool write_atomic(const std::filesystem::path& path, const std::string& data, std::string& error) {
    std::error_code ec;
    std::filesystem::create_directories(path.parent_path(), ec);
    const std::filesystem::path tmp = path.wstring() + L".tmp";
    HANDLE h = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        error = "cannot create " + tmp.u8string();
        return false;
    }
    DWORD written = 0;
    const bool ok = WriteFile(h, data.data(), static_cast<DWORD>(data.size()), &written, nullptr) && written == data.size() &&
                    FlushFileBuffers(h);
    CloseHandle(h);
    if (!ok) {
        DeleteFileW(tmp.c_str());
        error = "cannot write " + tmp.u8string();
        return false;
    }
    if (!MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        DeleteFileW(tmp.c_str());
        error = "cannot replace " + path.u8string();
        return false;
    }
    return true;
}

bool read_file(const std::filesystem::path& path, std::string& out) {
    std::ifstream in(path, std::ios::binary);
    if (!in) return false;
    std::ostringstream o;
    o << in.rdbuf();
    out = o.str();
    return true;
}

void write_async(const std::filesystem::path& path, std::string data) {
    Writer& w = writer();
    std::lock_guard<std::mutex> lock(w.m);
    if (w.stop) {   // after shutdown: write on this thread
        std::string error;
        write_atomic(path, data, error);
        return;
    }
    if (!w.thread.joinable()) w.thread = std::thread(&writer_loop);
    for (auto& job : w.queue)
        if (job.first == path) {   // the last data for a path wins
            job.second = std::move(data);
            return;
        }
    w.queue.emplace_back(path, std::move(data));
    w.cv.notify_one();
}

void flush() {
    Writer& w = writer();
    std::unique_lock<std::mutex> lock(w.m);
    w.idle.wait_for(lock, std::chrono::seconds(5), [&] { return w.queue.empty() && !w.busy; });
}

void shutdown() {
    Writer& w = writer();
    {
        std::lock_guard<std::mutex> lock(w.m);
        w.stop = true;
        w.cv.notify_all();
    }
    if (w.thread.joinable()) w.thread.join();
}

// ---- Settings ----
Settings::Settings(std::string file, int format) : file_(std::move(file)), format_(format) {}

void Settings::add_int(const std::string& key, long long def, long long low, long long high) {
    std::lock_guard<std::mutex> lock(mutex_);
    Value v{Type::integer};
    v.i_low = (std::min)(low, high);
    v.i_high = (std::max)(low, high);
    v.i = v.i_def = (std::clamp)(def, v.i_low, v.i_high);
    if (!values_.count(key)) order_.push_back(key);
    values_[key] = v;
}
void Settings::add_float(const std::string& key, double def, double low, double high) {
    std::lock_guard<std::mutex> lock(mutex_);
    Value v{Type::real};
    v.f_low = (std::min)(low, high);
    v.f_high = (std::max)(low, high);
    v.f = v.f_def = (std::clamp)(def, v.f_low, v.f_high);
    if (!values_.count(key)) order_.push_back(key);
    values_[key] = v;
}
void Settings::add_bool(const std::string& key, bool def) {
    std::lock_guard<std::mutex> lock(mutex_);
    Value v{Type::boolean};
    v.b = v.b_def = def;
    if (!values_.count(key)) order_.push_back(key);
    values_[key] = v;
}
void Settings::add_text(const std::string& key, const std::string& def, std::size_t max_length) {
    std::lock_guard<std::mutex> lock(mutex_);
    Value v{Type::text};
    v.max_length = max_length;
    v.s = v.s_def = def.substr(0, max_length);
    if (!values_.count(key)) order_.push_back(key);
    values_[key] = v;
}
void Settings::on_migrate(std::function<void(int, std::map<std::string, std::string>&)> migrate) {
    std::lock_guard<std::mutex> lock(mutex_);
    migrate_ = std::move(migrate);
}

bool Settings::parse_into(Value& v, const std::string& raw) const {
    const std::string t = trim(raw);
    switch (v.type) {
        case Type::integer: {
            char* end = nullptr;
            const long long n = std::strtoll(t.c_str(), &end, 10);
            if (t.empty() || !end || *end) return false;
            v.i = (std::clamp)(n, v.i_low, v.i_high);
            return v.i == n;
        }
        case Type::real: {
            char* end = nullptr;
            const double n = std::strtod(t.c_str(), &end);
            if (t.empty() || !end || *end || n != n) return false;
            v.f = (std::clamp)(n, v.f_low, v.f_high);
            return v.f == n;
        }
        case Type::boolean: {
            std::string l = t;
            for (auto& c : l) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
            if (l == "1" || l == "true" || l == "yes" || l == "on") v.b = true;
            else if (l == "0" || l == "false" || l == "no" || l == "off") v.b = false;
            else return false;
            return true;
        }
        case Type::text:
            v.s = t.substr(0, v.max_length);
            return v.s.size() == t.size();
    }
    return false;
}

std::string Settings::show(const Value& v) {
    char buf[64];
    switch (v.type) {
        case Type::integer: return std::to_string(v.i);
        case Type::real: std::snprintf(buf, sizeof(buf), "%.10g", v.f); return buf;
        case Type::boolean: return v.b ? "1" : "0";
        case Type::text: return v.s;
    }
    return {};
}

int Settings::load() {
    std::string data;
    const bool have = read_file(path(), data);
    std::lock_guard<std::mutex> lock(mutex_);
    for (auto& [k, v] : values_) {
        v.i = v.i_def;
        v.f = v.f_def;
        v.b = v.b_def;
        v.s = v.s_def;
    }
    extra_.clear();
    loaded_format_ = format_;
    if (!have) return static_cast<int>(values_.size());
    std::map<std::string, std::string> raw;
    int format = 1;
    std::istringstream in(data);
    std::string line;
    while (std::getline(in, line)) {
        line = trim(line);
        if (line.rfind("# format=", 0) == 0) {
            format = std::atoi(line.c_str() + 9);
            continue;
        }
        if (line.empty() || line[0] == '#' || line[0] == ';') continue;
        const auto eq = line.find('=');
        if (eq == std::string::npos) continue;
        raw[trim(line.substr(0, eq))] = line.substr(eq + 1);
    }
    loaded_format_ = format;
    if (format < format_ && migrate_) migrate_(format, raw);
    int bad = 0;
    for (auto& [k, v] : values_) {
        auto it = raw.find(k);
        if (it == raw.end() || !parse_into(v, it->second)) ++bad;
        if (it != raw.end()) raw.erase(it);
    }
    extra_ = std::move(raw);
    return bad;
}

std::string Settings::text() const {
    std::lock_guard<std::mutex> lock(mutex_);
    std::string out = "# format=" + std::to_string(format_) + "\r\n";
    for (const auto& k : order_) out += k + "=" + show(values_.at(k)) + "\r\n";
    for (const auto& [k, v] : extra_) out += k + "=" + v + "\r\n";
    return out;
}

bool Settings::save_now(std::string& error) { return write_atomic(path(), text(), error); }
void Settings::save_async() { write_async(path(), text()); }

std::filesystem::path Settings::path() const { return folder() / std::filesystem::u8path(file_); }

long long Settings::get_int(const std::string& key) const {
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = values_.find(key);
    return it != values_.end() && it->second.type == Type::integer ? it->second.i : 0;
}
double Settings::get_float(const std::string& key) const {
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = values_.find(key);
    return it != values_.end() && it->second.type == Type::real ? it->second.f : 0.0;
}
bool Settings::get_bool(const std::string& key) const {
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = values_.find(key);
    return it != values_.end() && it->second.type == Type::boolean && it->second.b;
}
std::string Settings::get_text(const std::string& key) const {
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = values_.find(key);
    return it != values_.end() && it->second.type == Type::text ? it->second.s : std::string();
}
bool Settings::set_int(const std::string& key, long long v) {
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = values_.find(key);
    if (it == values_.end() || it->second.type != Type::integer) return false;
    it->second.i = (std::clamp)(v, it->second.i_low, it->second.i_high);
    return true;
}
bool Settings::set_float(const std::string& key, double v) {
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = values_.find(key);
    if (it == values_.end() || it->second.type != Type::real || v != v) return false;
    it->second.f = (std::clamp)(v, it->second.f_low, it->second.f_high);
    return true;
}
bool Settings::set_bool(const std::string& key, bool v) {
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = values_.find(key);
    if (it == values_.end() || it->second.type != Type::boolean) return false;
    it->second.b = v;
    return true;
}
bool Settings::set_text(const std::string& key, const std::string& v) {
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = values_.find(key);
    if (it == values_.end() || it->second.type != Type::text) return false;
    it->second.s = v.substr(0, it->second.max_length);
    return true;
}

}  // namespace sw::mod_store
