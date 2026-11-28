// discord.hpp - Discord Rich Presence through the local Discord pipe (no server, no SDK).
//
// What is proven (the documented protocol of Discord's local IPC, and the tests of this repository with a fake Discord):
//   * Discord listens on the named pipes \\.\pipe\discord-ipc-0 .. 9. A frame is: uint32 opcode, uint32 length, JSON.
//   * Opcode 0 is the handshake {"v":1,"client_id":"<application id>"}; Discord answers with a frame whose JSON has
//     "evt":"READY". Then opcode 1 frames carry commands: SET_ACTIVITY with {"pid":N,"activity":{...}} (null clears).
//   * The activity may hold details and state (two lines), timestamps.start, assets (large/small image by the NAME of an art
//     asset of the application), and up to two buttons {label, url}. Discord shows the buttons to other people only.
//
// What it does here: a thread connects (and reconnects every retry_ms), asks the provider once per period for what to show
// and sends the activity when it changed. stop() clears the activity and closes the pipe. Everything fails quietly when Discord is
// not running.
//
//   #include "sw/services/discord.hpp"
//
//   static bool provider(sw::discord::Presence& p, void*) { p.details = "In the main menu"; p.state = "5 mods"; return true; }
//
//   sw::discord::Config config;
//   config.client_id = "1566180664066318356";
//   config.large_image = "logo";
//   config.buttons = {{"Download", "https://stormworks-tools.com/"}};
//   sw::discord::start(config, &provider, nullptr);
//   ...
//   sw::discord::stop();
//
// Not tested against a real Discord (only against a fake one in api_test).
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace sw::discord {

struct Button {
    std::string label;   // at most 32 characters
    std::string url;     // http or https
};

struct Config {
    std::string client_id;                 // the Application ID of the Discord application
    std::string large_image, large_text;   // names of art assets of the application
    std::string small_image, small_text;
    std::vector<Button> buttons;           // at most two are sent
    std::string pipe_prefix = "\\\\.\\pipe\\discord-ipc-";   // + 0 .. pipes-1
    int pipes = 10;
    unsigned period_ms = 1000;             // how often the provider is asked
    unsigned retry_ms = 15000;             // how often a connection is tried while there is none
};

struct Presence {
    std::string details, state;
    std::int64_t start = 0;                // unix time of the start; 0 = none
};

// Called on the presence thread once per period. Return false to show nothing (the activity is cleared).
using Provider = bool (*)(Presence& out, void* user);

// Starts the thread. False when the client id is empty, a button is unusable or it is running already.
bool start(const Config& config, Provider provider, void* user);
// Clears the activity, closes the pipe, ends the thread. Harmless when it is not running.
void stop();
// Discord answered the handshake with READY and the pipe is open.
bool connected();

// The pieces, public for the tests.
std::string json_escape(const std::string& text);
std::string activity_json(const Config& config, const Presence& presence);   // the object for "activity"
bool valid_url(const std::string& url);                                      // http:// or https://, no spaces or quotes

}  // namespace sw::discord
