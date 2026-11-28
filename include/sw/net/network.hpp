// network.hpp - the messages of the game: what they are called, what id they have, and a way to watch them.
//
// What is proven (REPORT 3.115; static, checked on the file):
//
//  * The game has FIVE families of messages, each with its own id space. All have RTTI names.
//
//      s2c_event      195   server -> client events, ids 1..195       (c_server_to_client_event_*)
//      c2s_request    112   client -> server requests, ids 1..112     (c_client_to_server_request_*)
//      game_to_logic   60   commands to the logic thread              (c_event_game_to_logic_*)
//      logic_to_game   59   events from the logic thread              (c_event_logic_to_game_*)
//      net_message     17   handshake / update messages of the connection (no id in the object)
//
//  * A message object starts with its vtable at +0 and its id at +8 (s2c_event, c2s_request: the
//    constructor stores it; the internal families: vtable slot 1 returns it, `mov eax, id; ret`).
//  * For the network families vtable slot 0 is the SERIALISER, one function for both directions: the
//    second argument is a stream whose byte at +0x14 says read (0) or write (1); every field is moved
//    as a full 32-bit value (REPORT 3.107).
//  * The client handles an s2c_event in one switch (0x85f6a0, jump table 0x863d4c, index id - 1); the
//    server handles a c2s_request in another (0x855e20, table 0x85a2dc, index id - 1). The table
//    gives the case block of every id; most blocks call one function with the message - the
//    handler_hint (232 of 307).
//
//   #include "sw/net/network.hpp"
//
//   const auto* m = sw::net::find(sw::net::Family::s2c_event, "add_map_object");   // id 58
//   sw::net::watch();                                                                // once
//   sw::net::on_message(sw::net::Family::c2s_request, 2, my_callback, nullptr);      // chat messages
//
// The callbacks run on the thread of the game, in the hook of the serialiser. When the message is
// WRITTEN (writing == true) the object is complete and you can read its fields; when it is READ the
// object is filled only afterwards - use on_handled() to see a message after it has been read.
// FIELDS (REPORT 3.116). fields() gives the layout of a message as the serialiser moves it: offset, width and
// kind in stream order - no NAMES, the code has none. The read_* functions read a field of a live message
// safely (false when the memory is not readable). For add_map_object (id 58) the layout was checked against the
// function that stores the message (0x58bc10): every offset it copies lies inside a field.
// NET MESSAGE IDS (REPORT 3.117). The 17 net_message classes have an id after all: a 32-bit value at [msg + 8] (the same u32
// that goes on the wire in front of the body, bundle serialiser 0x23cc80). net_id() gives it and find(Family::net_message, id)
// works. Message 8 (server_to_client_update) carries a bundle of s2c events at +0x18, message 3 (client_to_server_request) a
// bundle of c2s requests at +0x18.
// INTERNAL EVENTS: game_to_logic / logic_to_game have no serialiser; the payload starts at +8. The members that the creation
// site writes are in mapping/.../packet_fields_internal.tsv (and the bindings); the two dispatchers are
// kRvaGameToLogicDispatch (logic thread) and kRvaLogicToGameDispatch (game thread).
// No message is changed or created here.
#pragma once

#include "sw/generated/packet_fields.hpp"
#include "sw/generated/network2.hpp"
#include "sw/generated/packets.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace sw::net {

// ---- the tables (no game needed) ------------------------------------------------------------
const MessageInfo* find(Family family, std::uint16_t id);
const MessageInfo* find(Family family, const char* name);          // the short name, e.g. "add_map_object"
const MessageInfo* find_class(const char* class_name);             // the RTTI name
std::vector<const MessageInfo*> messages(Family family);
const char* to_string(Family family);                             // "s2c_event", ...
std::size_t count(Family family);

// The message an object is, by its vtable: nullptr if the address is not readable or not a message.
// Needs the runtime (the vtable is compared with the table).
const MessageInfo* identify(const void* object);

// The id stored in an object of a network family (at +8), 0 if unreadable.
std::uint32_t read_id(const void* object);

// The id of a net_message class (1..17; 0 if info is not a net_message). No game needed.
std::uint8_t net_id(const MessageInfo& info);

// ---- the fields of a message (no game needed for the table) ----------------------------------
std::vector<const FieldInfo*> fields(const MessageInfo& info);

// Safe reads of a field of a live message (the offset is inside the message object).
bool read_u8(const void* message, std::uint16_t offset, std::uint8_t& out);
bool read_u16(const void* message, std::uint16_t offset, std::uint16_t& out);
bool read_u32(const void* message, std::uint16_t offset, std::uint32_t& out);
bool read_u64(const void* message, std::uint16_t offset, std::uint64_t& out);
bool read_f32(const void* message, std::uint16_t offset, float& out);
bool read_f64(const void* message, std::uint16_t offset, double& out);
// An mm_string field (kind string16).
bool read_string(const void* message, std::uint16_t offset, std::string& out);
// Three doubles (a block of 24 bytes that holds a position).
bool read_vec3d(const void* message, std::uint16_t offset, double out[3]);

// ---- watching (needs the game) --------------------------------------------------------------
// Called inside the serialiser of the message. `message` is the object, `stream` the stream.
using MessageCallback = void (*)(const MessageInfo& info, void* message, void* stream, bool writing, void* user);
// Called after the message was read, inside the function that handles it (the handler_hint).
using HandledCallback = void (*)(const MessageInfo& info, void* message, void* user);

// Prepares the hooks. False if the game does not match or this is the 32 bit build.
bool watch();

// Calls `callback` every time the message is read or written. False before watch(), for the internal
// families (their slot 0 is a destructor) and for a serialiser that cannot be hooked.
bool on_message(Family family, std::uint16_t id, MessageCallback callback, void* user);

// Calls `callback` after an s2c_event / c2s_request was read, in its handler. Only for ids that have a
// handler_hint. The message is found among the first three arguments of the handler by its vtable.
bool on_handled(Family family, std::uint16_t id, HandledCallback callback, void* user);

// How many times the serialiser of this message ran since on_message / on_handled hooked it.
std::uint64_t seen(Family family, std::uint16_t id);

// Removes the callbacks of this module.
void unwatch();

}  // namespace sw::net
