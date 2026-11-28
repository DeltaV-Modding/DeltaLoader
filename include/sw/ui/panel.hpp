// panel.hpp - a full-screen panel of a mod over the game: a picture drawn at the end of every
// frame, a pointer of its own, and the input taken away from the game while it is open.
//
// What it is built on (all proven elsewhere, nothing new in the game is assumed):
//   * the frame end of sw/render.hpp (the swap 0x90740, GL context current, framebuffer 0 holds the
//     finished frame) - the panel is one textured quad and a pointer, drawn with its own shader and
//     vertex array; every piece of GL state it touches is saved and put back;
//   * the GLFW window of sw/input.hpp: the five callbacks the game installs at window + 0x308 (mouse
//     button), +0x310 (cursor), +0x320 (scroll), +0x328 (key), +0x330 (char), the key state bytes at
//     window + 0x80 + key, the mouse button state bytes at window + 0x78 and the HWND at window + 0x348;
//   * glfwPollEvents (0x96d80), hooked at its entry: that is the main thread just before GLFW calls the
//     callbacks, so opening and closing (swapping the five pointers) happens there.
// While the panel is open the game gets no key, character, mouse or scroll event (no walking, no mouse
// look, no clicks). On opening, every key and mouse button GLFW holds as pressed is released to the game
// first, so nothing stays held. The cursor mode is not touched: in first person the system cursor stays
// hidden and the panel draws its own pointer, moved by the cursor deltas GLFW reports.
//
// NOT proven: that the swap / poll / window procedure run on one thread (the open / close requests are
// applied in the poll hook for that reason), and that the mouse button bytes are at +0x78 (GLFW 3 keeps
// `mouseButtons[8]` right before `keys[]`; only values 0 / 1 are taken as states). Not run in the game.
//
//   #include "sw/ui/panel.hpp"
//   sw::panel::start();
//   sw::panel::set_image(std::move(picture));   // window-sized BGRA, any thread
//   sw::panel::open(true);
//   for (const auto& e : sw::panel::take_events()) ...
#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace sw::panel {

// The picture: width * height pixels, BGRA in memory (0xAARRGGBB as a uint32), straight alpha, top row first.
struct Image {
    int width = 0;
    int height = 0;
    std::vector<std::uint32_t> pixels;
    std::uint64_t serial = 0;   // set_image numbers every picture; the texture is uploaded when it changes
};

struct Event {
    enum class Kind { key, character, button, scroll, move } kind = Kind::key;
    int key = 0;          // key: GLFW key code; button: 0 left, 1 right, 2 middle
    int action = 0;       // key / button: 0 release, 1 press, 2 repeat
    int mods = 0;
    std::uint32_t codepoint = 0;   // character
    double x = 0, y = 0;  // scroll: offsets; move: the pointer in window pixels after the move
};

// Hooks the frame end and the event poll (needs sw::render::watch() and sw::input::watch(); calls them).
// False if the game does not match.
bool start();
// Closes the panel (callbacks back to the game), removes the drawing; waits for callbacks in flight.
void stop();

// Opens or closes the panel; takes effect at the next event poll of the game.
void open(bool yes);
bool is_open();           // the state that is in effect (not the request)

// The picture to show, scaled to the window if its size differs. Thread-safe.
void set_image(Image image);
// Fades the picture in when the panel opens (seconds, 0 = at once).
void set_fade(double seconds);

// The client area of the game window in pixels (false when there is no window yet).
bool window_size(int& width, int& height);

// The pointer of the panel in window pixels (top left 0,0).
void pointer(double& x, double& y);

// The input that arrived while the panel was open, oldest first, and empties the queue.
std::vector<Event> take_events();

// What the panel saw, for a log when something does not show: event polls of the game (the hook
// that opens and closes), frame ends, frames drawn while open, frames that could not be drawn (the
// panel closes itself then, so the game never loses its input with nothing on the screen), and why
// the last one failed.
struct Stats {
    std::uint64_t polls = 0, frames = 0, drawn = 0, failed = 0;
    const char* last_error = "";
};
Stats stats();

// ---- for tests (no game): the drawing and the callback swap on their own ---------------------------------------

// Draws the picture and the pointer into the framebuffer that is bound, for a viewport of width x height,
// with the GL functions of the current context. Saves and restores the state it changes. False if a GL
// function or the shader is missing.
bool draw_now(const Image& image, int width, int height, double pointer_x, double pointer_y, float alpha,
              unsigned framebuffer = 0);
// Frees the GL objects of draw_now (current context).
void release_gl();

// The five callback slots of a GLFW window and the panel's replacements. swap_callbacks(window, true)
// stores the game's five pointers and puts the panel's in their place (releasing held keys and buttons
// through the game's own callbacks first); swap_callbacks(window, false) puts them back.
bool swap_callbacks(void* window, bool to_panel);

inline constexpr std::size_t kOffWindowMouseButtons = 0x78;
inline constexpr std::size_t kOffWindowKeys = 0x80;
inline constexpr std::size_t kOffCallbackMouseButton = 0x308;
inline constexpr std::size_t kOffCallbackCursor = 0x310;
inline constexpr std::size_t kOffCallbackScroll = 0x320;
inline constexpr std::size_t kOffCallbackKey = 0x328;
inline constexpr std::size_t kOffCallbackChar = 0x330;
inline constexpr std::size_t kOffWindowHwnd = 0x348;
inline constexpr std::uint32_t kRvaGlfwPollEvents = 0x96d80;
inline constexpr int kGlfwKeyLast = 348;

}  // namespace sw::panel
