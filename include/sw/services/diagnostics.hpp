// diagnostics.hpp - what the loader and the mods of this process are doing, read only (todo D7, REPORT 3.232).
//
//   auto r = sw::diagnostics::collect();       // runtime, hooks, every mod's status, the task queues, the peer messages
//   sw::mod::log("%s", sw::diagnostics::text(r).c_str());
//   sw::diagnostics::write_json(r);             // %TEMP%\deltaloader\diagnostics-<pid>.json (the launcher's "Diagnostics")
//
// Nothing here changes the game or a mod. The fail-closed report of the mapping (SHA-256, signatures) is part of it as it is.
#pragma once

#include "sw/services/mod_status.hpp"
#include "sw/net/peer.hpp"
#include "sw/services/tasks.hpp"

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace sw::diagnostics {

struct Report {
    // the runtime of this module
    bool attached = false, server = false, hash_ok = false, signatures_ok = false;
    std::size_t signature_matches = 0, signature_total = 0;
    std::uint64_t base = 0;
    std::string image, error;
    std::size_t hooks = 0;   // targets hooked by this module
    // every mod of the process
    std::vector<mod_status::Report> mods;
    // this module's queues and messages
    tasks::Stats game_queue, render_queue;
    bool game_queue_running = false, render_queue_running = false;
    peer::Stats peer;
    std::uint32_t pid = 0;
};

Report collect();
std::string text(const Report& r);
std::string json(const Report& r);
// Writes json(r) atomically; the default path is %TEMP%\deltaloader\diagnostics-<pid>.json.
bool write_json(const Report& r, const std::filesystem::path& path = {});

}  // namespace sw::diagnostics
