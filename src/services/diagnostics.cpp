// diagnostics.cpp - what the loader and the mods are doing (todo D7, REPORT 3.232). See sw/diagnostics.hpp.

#include "sw/services/diagnostics.hpp"

#include "sw/core/hook.hpp"
#include "sw/services/mod_store.hpp"
#include "sw/core/runtime.hpp"

#include <windows.h>

#include <cstdio>
#include <sstream>

namespace sw::diagnostics {

namespace {

std::string narrow(const std::wstring& w) {
    if (w.empty()) return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), nullptr, 0, nullptr, nullptr);
    std::string s(static_cast<std::size_t>(n > 0 ? n : 0), '\0');
    if (n > 0) WideCharToMultiByte(CP_UTF8, 0, w.c_str(), static_cast<int>(w.size()), s.data(), n, nullptr, nullptr);
    return s;
}

std::string esc(const std::string& s) {
    std::string o;
    for (const char c : s) {
        if (c == '"' || c == '\\') o += '\\', o += c;
        else if (static_cast<unsigned char>(c) < 0x20) {
            char b[8];
            std::snprintf(b, sizeof(b), "\\u%04x", c);
            o += b;
        } else o += c;
    }
    return o;
}

void queue_json(std::ostringstream& o, const char* name, const tasks::Stats& s, bool running) {
    o << "\"" << name << "\":{\"running\":" << (running ? "true" : "false") << ",\"posted\":" << s.posted << ",\"ran\":" << s.ran
      << ",\"rejected\":" << s.rejected << ",\"over_budget\":" << s.over_budget << ",\"cancelled\":" << s.cancelled
      << ",\"pending\":" << s.pending << ",\"slowest_ms\":" << s.slowest_ms << "}";
}

}  // namespace

Report collect() {
    Report r;
    const auto st = Runtime::get().status();
    r.attached = st.attached;
    r.server = st.server;
    r.hash_ok = st.hash_ok;
    r.signatures_ok = st.signatures_ok;
    r.signature_matches = st.signature_matches;
    r.signature_total = st.signature_total;
    r.base = st.base;
    r.image = narrow(st.image_path);
    r.error = st.error;
    r.hooks = Hook::count();
    r.mods = mod_status::loaded();
    r.game_queue = tasks::stats(tasks::Queue::game);
    r.render_queue = tasks::stats(tasks::Queue::render);
    r.game_queue_running = tasks::running(tasks::Queue::game);
    r.render_queue_running = tasks::running(tasks::Queue::render);
    r.peer = peer::stats();
    r.pid = GetCurrentProcessId();
    return r;
}

std::string text(const Report& r) {
    std::ostringstream o;
    o << "runtime: " << (r.attached ? "attached" : "not attached") << (r.server ? " (dedicated server)" : "") << ", SHA-256 "
      << (r.hash_ok ? "ok" : "MISMATCH") << ", signatures " << r.signature_matches << "/" << r.signature_total << ", hooks " << r.hooks;
    if (!r.error.empty()) o << ", " << r.error;
    o << "\n";
    for (const auto& m : r.mods) o << "mod " << mod_status::line(m) << "\n";
    o << "game queue: " << r.game_queue.ran << " ran, " << r.game_queue.pending << " pending, " << r.game_queue.rejected << " refused, "
      << r.game_queue.over_budget << " over budget; render queue: " << r.render_queue.ran << " ran, " << r.render_queue.rejected
      << " refused, " << r.render_queue.over_budget << " over budget\n";
    o << "peer: " << r.peer.written << " sent, " << r.peer.received << " received, " << r.peer.dropped << " dropped, " << r.peer.refused
      << " refused, " << r.peer.connections << " connection(s)";
    return o.str();
}

std::string json(const Report& r) {
    std::ostringstream o;
    o << "{\"pid\":" << r.pid << ",\"runtime\":{\"attached\":" << (r.attached ? "true" : "false") << ",\"server\":" << (r.server ? "true" : "false")
      << ",\"hash_ok\":" << (r.hash_ok ? "true" : "false") << ",\"signatures_ok\":" << (r.signatures_ok ? "true" : "false")
      << ",\"signature_matches\":" << r.signature_matches << ",\"signature_total\":" << r.signature_total << ",\"base\":" << r.base
      << ",\"image\":\"" << esc(r.image) << "\",\"error\":\"" << esc(r.error) << "\",\"hooks\":" << r.hooks << "},\"mods\":[";
    for (std::size_t i = 0; i < r.mods.size(); ++i) {
        const auto& m = r.mods[i];
        o << (i ? "," : "") << "{\"mod\":\"" << esc(m.mod) << "\",\"dll\":\"" << esc(m.dll) << "\",\"level\":\"" << mod_status::level_name(m.level)
          << "\",\"worst\":\"" << mod_status::level_name(m.worst) << "\",\"message\":\"" << esc(m.message) << "\",\"features\":[";
        for (std::size_t k = 0; k < m.features.size(); ++k)
            o << (k ? "," : "") << "{\"name\":\"" << esc(m.features[k].name) << "\",\"level\":\"" << mod_status::level_name(m.features[k].level)
              << "\",\"message\":\"" << esc(m.features[k].message) << "\"}";
        o << "]}";
    }
    o << "],";
    queue_json(o, "game_queue", r.game_queue, r.game_queue_running);
    o << ",";
    queue_json(o, "render_queue", r.render_queue, r.render_queue_running);
    o << ",\"peer\":{\"queued\":" << r.peer.queued << ",\"written\":" << r.peer.written << ",\"dropped\":" << r.peer.dropped
      << ",\"refused\":" << r.peer.refused << ",\"received\":" << r.peer.received << ",\"bad_blocks\":" << r.peer.bad_blocks
      << ",\"connections\":" << r.peer.connections << "}}";
    return o.str();
}

bool write_json(const Report& r, const std::filesystem::path& path) {
    std::filesystem::path p = path;
    if (p.empty()) {
        wchar_t tmp[MAX_PATH] = {};
        GetTempPathW(MAX_PATH, tmp);
        p = std::filesystem::path(tmp) / L"deltaloader" / (L"diagnostics-" + std::to_wstring(r.pid) + L".json");
    }
    std::string error;
    return mod_store::write_atomic(p, json(r), error);
}

}  // namespace sw::diagnostics
