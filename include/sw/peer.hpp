// peer.hpp - messages between the mods of a server and the mods of its players (todo D5, REPORT 3.232). EXPERIMENTAL.
//
// Built on the way of the mod handshake (3.230): every packet of the connection is one bundle written and read by
// net_message_bundle_serialise (client 0x23cc80, server 0x16e4a0); the bytes behind a bundle are never read by a game without
// DeltaLoader. A message travels in a "DLPM" block (net_blocks.hpp) behind the next bundle that goes to the other side, so it
// costs no packet of its own and never changes a vanilla message.
//
//   sw::peer::start();                                              // once, from sw_mod_start()
//   sw::peer::on_message("my_mod.weather", &got, nullptr);          // channel: "<mod>.<topic>", up to 47 characters
//   sw::peer::send("my_mod.weather", data, size);                   // player -> server; server -> every player
//   void got(const sw::peer::Message& m, void*) { if (m.from_server) ...; sw::peer::reply(m, ...); }
//
// Authority: a player's game can only send to the server; only the server sends to players (all of them, or back to the
// connection a message came from with reply()). Message.from_server says which side wrote it - a server should check what a
// player may ask for. Limits: 1024 bytes per message, 64 messages queued per connection (older ones are dropped and counted),
// 16 KB of messages behind one bundle. Delivery: send() returns false when the message was refused (too big, queue full, not
// started); stats() counts what was written behind a bundle and what arrived. There is no acknowledgement: a message is "sent"
// once it is behind a bundle; a lost packet is resent by the game's own reliable layer only if the bundle is.
// Callbacks run on the network thread of the game: copy the data and return.
//
// NOT proven: who reads the bundles of which connection on the server (a connection is known only by the ring of messages the
// bundle serialiser gets, so reply() goes to "the connection of that ring"); that every connection's bundles pass through the
// same function. Not tried with two machines - do not call it supported before that.
#pragma once

#include <cstddef>
#include <cstdint>

namespace sw::peer {

inline constexpr std::size_t kMaxPayload = 1024;
inline constexpr std::size_t kMaxQueued = 64;
inline constexpr std::size_t kMaxPerBundle = 16 * 1024;

struct Message {
    const char* channel;
    const std::uint8_t* data;
    std::size_t size;
    bool from_server;
    const void* connection;   // for reply(): the ring of the bundle it came in
};
using Callback = void (*)(const Message& message, void* user);

bool start();   // hooks the bundle serialiser of this build (client or server); false when its bytes differ
void stop();
bool is_server();

bool on_message(const char* channel, Callback callback, void* user);
void remove(const char* channel);

bool send(const char* channel, const void* data, std::size_t size);
bool reply(const Message& to, const char* channel, const void* data, std::size_t size);

struct Stats {
    std::uint64_t queued = 0, written = 0, dropped = 0, refused = 0, received = 0, bad_blocks = 0;
    std::size_t connections = 0;
};
Stats stats();

// ---- for tests (no game): the halves of the detour on a fake ring and stream ----
namespace testing {
struct Ring { void** data; std::uint32_t cap, head, count; };
struct Stream { void* buffer; std::uint8_t* cursor; std::uint32_t left; std::uint8_t write; };
void set_side(bool server);
void after_write(Ring* ring, Stream* stream);
void after_read(Ring* ring, Stream* stream);
void reset();
}  // namespace testing

}  // namespace sw::peer
