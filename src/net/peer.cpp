// peer.cpp - messages between the mods of a server and its players (todo D5, REPORT 3.232). See sw/peer.hpp. EXPERIMENTAL.

#include "sw/net/peer.hpp"

#include "sw/core/hook.hpp"
#include "sw/net/net_blocks.hpp"

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cstring>
#include <deque>
#include <map>
#include <mutex>
#include <string>
#include <vector>

namespace sw::peer {

namespace {

using testing::Ring;
using testing::Stream;

// net_message_bundle_serialise, the same bytes as in mod_handshake.cpp (REPORT 3.230)
constexpr std::uint32_t kRvaBundleClient = 0x23cc80;
constexpr std::uint32_t kRvaBundleServer = 0x16e4a0;
constexpr unsigned char kBundlePrologue[] = {0x48, 0x89, 0x5c, 0x24, 0x20, 0x4c, 0x89, 0x44, 0x24, 0x18, 0x55, 0x56, 0x57, 0x41,
                                             0x54, 0x41, 0x55, 0x41, 0x56, 0x41, 0x57, 0x48, 0x81, 0xec, 0xc0, 0x00, 0x00, 0x00};
constexpr ULONGLONG kStaleMs = 60000;
constexpr std::size_t kMaxConnections = 64;

struct Packet {
    std::string channel;
    std::vector<std::uint8_t> data;
};
struct Connection {
    std::deque<Packet> out;
    ULONGLONG seen = 0;
};
struct Listener {
    Callback fn;
    void* user;
};

std::mutex g_mutex;
bool g_server = false;
std::map<const void*, Connection> g_connections;   // server: one per ring; client: key nullptr
std::map<std::string, Listener> g_listeners;
Stats g_stats;
using BundleFn = void (*)(Ring*, Stream*);
BundleFn g_original = nullptr;
void* g_target = nullptr;

bool safe_copy(void* to, const void* from, std::size_t n) {
    __try {
        std::memcpy(to, from, n);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool valid_channel(const char* c) { return c && *c && std::strlen(c) <= 47; }

void prune(ULONGLONG now) {
    for (auto it = g_connections.begin(); it != g_connections.end();) {
        if (it->first && now - it->second.seen > kStaleMs) it = g_connections.erase(it);
        else ++it;
    }
}

bool queue_to(Connection& c, const char* channel, const void* data, std::size_t size) {
    if (c.out.size() >= kMaxQueued) {
        c.out.pop_front();
        ++g_stats.dropped;
    }
    Packet p;
    p.channel = channel;
    p.data.assign(static_cast<const std::uint8_t*>(data), static_cast<const std::uint8_t*>(data) + size);
    c.out.push_back(std::move(p));
    ++g_stats.queued;
    return true;
}

void put16(std::vector<std::uint8_t>& b, std::uint32_t v) {
    b.push_back(static_cast<std::uint8_t>(v));
    b.push_back(static_cast<std::uint8_t>(v >> 8));
}
void put32(std::vector<std::uint8_t>& b, std::uint32_t v) {
    put16(b, v & 0xffff);
    put16(b, v >> 16);
}

}  // namespace

namespace testing {

void set_side(bool server) {
    std::lock_guard<std::mutex> lock(g_mutex);
    g_server = server;
}

void reset() {
    std::lock_guard<std::mutex> lock(g_mutex);
    g_connections.clear();
    g_listeners.clear();
    g_stats = Stats{};
}

void after_write(Ring* ring, Stream* stream) {
    if (!stream || !stream->cursor) return;
    std::vector<std::uint8_t> block;
    std::size_t taken = 0;
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        auto it = g_connections.find(g_server ? static_cast<const void*>(ring) : nullptr);
        if (it == g_connections.end() || it->second.out.empty()) return;
        auto& out = it->second.out;
        std::vector<std::uint8_t> payload;
        put16(payload, 0);   // count, set below
        std::uint32_t count = 0;
        for (const auto& p : out) {
            const std::size_t need = 1 + p.channel.size() + 2 + p.data.size();
            if (payload.size() + need > kMaxPerBundle) break;
            payload.push_back(static_cast<std::uint8_t>(p.channel.size()));
            payload.insert(payload.end(), p.channel.begin(), p.channel.end());
            put16(payload, static_cast<std::uint32_t>(p.data.size()));
            payload.insert(payload.end(), p.data.begin(), p.data.end());
            ++count;
        }
        payload[0] = static_cast<std::uint8_t>(count);
        payload[1] = static_cast<std::uint8_t>(count >> 8);
        put32(block, net_blocks::kMagicPeer);
        put32(block, static_cast<std::uint32_t>(8 + payload.size() + 4));
        block.insert(block.end(), payload.begin(), payload.end());
        put32(block, net_blocks::fnv1a(payload.data(), payload.size()));
        if (block.size() > stream->left) return;   // no room in this packet: the next one
        taken = count;
        out.erase(out.begin(), out.begin() + static_cast<std::ptrdiff_t>(count));
        g_stats.written += count;
    }
    if (!taken) return;
    std::memcpy(stream->cursor, block.data(), block.size());
    stream->cursor += block.size();
    stream->left -= static_cast<std::uint32_t>(block.size());
}

void after_read(Ring* ring, Stream* stream) {
    if (!stream || !stream->cursor) return;
    const void* key = g_server ? static_cast<const void*>(ring) : nullptr;
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        const ULONGLONG now = GetTickCount64();
        if (g_connections.size() < kMaxConnections || g_connections.count(key)) g_connections[key].seen = now;
        prune(now);
    }
    if (stream->left < 12) return;
    std::uint32_t magic = 0;
    if (!safe_copy(&magic, stream->cursor, 4) || (magic != net_blocks::kMagicPeer && magic != net_blocks::kMagicHandshake)) return;
    std::vector<std::uint8_t> copy((std::min)(static_cast<std::size_t>(stream->left), 2 * net_blocks::kMaxBlock));
    if (!safe_copy(copy.data(), stream->cursor, copy.size())) return;
    std::size_t offset = 0, length = 0;
    if (!net_blocks::find(copy.data(), copy.size(), net_blocks::kMagicPeer, offset, length)) return;
    const std::uint8_t* b = copy.data() + offset;
    const std::uint8_t* payload = b + 8;
    const std::size_t psize = length - 12;
    if (net_blocks::rd32(b + length - 4) != net_blocks::fnv1a(payload, psize) || psize < 2) {
        std::lock_guard<std::mutex> lock(g_mutex);
        ++g_stats.bad_blocks;
        return;
    }
    const std::uint32_t count = payload[0] | payload[1] << 8;
    std::size_t at = 2;
    for (std::uint32_t i = 0; i < count; ++i) {
        if (at + 1 > psize) break;
        const std::size_t clen = payload[at++];
        if (at + clen + 2 > psize) break;
        std::string channel(reinterpret_cast<const char*>(payload + at), clen);
        at += clen;
        const std::size_t dlen = payload[at] | payload[at + 1] << 8;
        at += 2;
        if (at + dlen > psize || dlen > kMaxPayload) break;
        Listener l{nullptr, nullptr};
        {
            std::lock_guard<std::mutex> lock(g_mutex);
            ++g_stats.received;
            auto it = g_listeners.find(channel);
            if (it != g_listeners.end()) l = it->second;
        }
        if (l.fn) {
            Message m{channel.c_str(), payload + at, dlen, !g_server, key};
            l.fn(m, l.user);
        }
        at += dlen;
    }
}

}  // namespace testing

namespace {

void bundle_detour(Ring* ring, Stream* stream) {
    std::uint8_t write = 0;
    if (stream) safe_copy(&write, &stream->write, 1);
    g_original(ring, stream);
    if (write) testing::after_write(ring, stream);
    else testing::after_read(ring, stream);
}

}  // namespace

bool start() {
    if (g_target) return true;
    wchar_t exe[MAX_PATH] = {};
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    std::wstring name(exe);
    name = name.substr(name.find_last_of(L"\\/") + 1);
    for (auto& c : name) c = static_cast<wchar_t>(towlower(c));
    const bool server = name == L"server64.exe";
    auto* target = reinterpret_cast<unsigned char*>(GetModuleHandleW(nullptr)) + (server ? kRvaBundleServer : kRvaBundleClient);
    unsigned char got[sizeof(kBundlePrologue)] = {};
    if (!safe_copy(got, target, sizeof(got)) || std::memcmp(got, kBundlePrologue, sizeof(got)) != 0) return false;
    testing::set_side(server);
    void* original = nullptr;
    std::string error;
    if (Hook::install_detour(target, reinterpret_cast<void*>(&bundle_detour), &original, error) != HookStatus::ok) return false;
    g_original = reinterpret_cast<BundleFn>(original);
    g_target = target;
    return true;
}

void stop() {
    if (!g_target) return;
    std::string error;
    Hook::remove_detour(g_target, reinterpret_cast<void*>(&bundle_detour), error);
    g_target = nullptr;
}

bool is_server() {
    std::lock_guard<std::mutex> lock(g_mutex);
    return g_server;
}

bool on_message(const char* channel, Callback callback, void* user) {
    if (!valid_channel(channel) || !callback) return false;
    std::lock_guard<std::mutex> lock(g_mutex);
    g_listeners[channel] = {callback, user};
    return true;
}

void remove(const char* channel) {
    if (!channel) return;
    std::lock_guard<std::mutex> lock(g_mutex);
    g_listeners.erase(channel);
}

bool send(const char* channel, const void* data, std::size_t size) {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (!valid_channel(channel) || size > kMaxPayload || (size && !data)) {
        ++g_stats.refused;
        return false;
    }
    if (!g_server) return queue_to(g_connections[nullptr], channel, data, size);
    if (g_connections.empty()) {
        ++g_stats.refused;   // no player connected
        return false;
    }
    for (auto& [ring, c] : g_connections)
        if (ring) queue_to(c, channel, data, size);
    return true;
}

bool reply(const Message& to, const char* channel, const void* data, std::size_t size) {
    std::lock_guard<std::mutex> lock(g_mutex);
    if (!valid_channel(channel) || size > kMaxPayload || (size && !data)) {
        ++g_stats.refused;
        return false;
    }
    auto it = g_connections.find(g_server ? to.connection : nullptr);
    if (it == g_connections.end()) {
        ++g_stats.refused;
        return false;
    }
    return queue_to(it->second, channel, data, size);
}

Stats stats() {
    std::lock_guard<std::mutex> lock(g_mutex);
    Stats s = g_stats;
    s.connections = g_connections.size();
    return s;
}

}  // namespace sw::peer
