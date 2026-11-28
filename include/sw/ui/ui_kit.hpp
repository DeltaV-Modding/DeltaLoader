// ui_kit.hpp - windows of a mod made of containers, labels, buttons and toggles, in the look of the game's menus (todo D6,
// REPORT 3.232). Drawn with GDI+ into a picture for sw/panel.hpp (the panel takes the input from the game while it is open).
//
//   sw::ui_kit::Window w("My mod");                               // a card in the middle of the screen
//   auto& col = w.root();                                         // a vertical container
//   col.label("Physics step");
//   auto& row = col.row();                                        // a horizontal container
//   row.button("60 Hz", [] { set(60); });
//   row.toggle("Sleep far vehicles", true, [](bool on) { ... });
//   w.run();                                                      // opens the panel, draws, handles clicks until closed
//
// Rules: build and change a window on the mod's own thread (not in a game callback); run() blocks that thread until the window
// is closed (Escape, the close button, or close() from a callback) and returns at once when the mod is unloaded (the stop
// callback). Callbacks run on the thread that called run(). Widgets belong to their container (no raw pointers to keep); a
// window that goes out of scope closes the panel. The existing menu (ui.hpp), panel (panel.hpp) and render APIs stay as they are.
// The layout and the drawing work without the game (render(), click()), which is what the test uses.
#pragma once

#include "sw/ui/panel.hpp"

#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace sw::ui_kit {

struct Box {
    float x = 0, y = 0, w = 0, h = 0;
    bool contains(double px, double py) const { return px >= x && px < x + w && py >= y && py < y + h; }
};

class Widget {
public:
    virtual ~Widget() = default;
    virtual void measure(float scale, float& w, float& h) const = 0;
    virtual void place(const Box& box, float scale) { box_ = box; (void)scale; }
    virtual bool click(double x, double y) { (void)x; (void)y; return false; }
    virtual bool hover(double x, double y) { bool was = hovered_; hovered_ = box_.contains(x, y); return was != hovered_; }
    const Box& box() const { return box_; }
    virtual void draw(void* graphics, float scale) const = 0;

protected:
    Box box_;
    bool hovered_ = false;
};

class Container : public Widget {
public:
    explicit Container(bool horizontal) : horizontal_(horizontal) {}
    void label(std::string text, bool heading = false);
    void button(std::string text, std::function<void()> on_click);
    void toggle(std::string text, bool on, std::function<void(bool)> on_change);
    Container& row();
    Container& column();
    std::size_t size() const { return children_.size(); }
    void clear() { children_.clear(); }

    void measure(float scale, float& w, float& h) const override;
    void place(const Box& box, float scale) override;
    bool click(double x, double y) override;
    bool hover(double x, double y) override;
    void draw(void* graphics, float scale) const override;

private:
    bool horizontal_;
    std::vector<std::unique_ptr<Widget>> children_;
};

class Window {
public:
    explicit Window(std::string title);
    ~Window();
    Container& root() { return root_; }

    // The picture for a window of width x height and the layout behind it (no game needed).
    sw::panel::Image render(int width, int height);
    // A click at (x, y) of the last render(): true when a widget took it (the window redraws).
    bool click(double x, double y);
    bool hover(double x, double y);
    void close() { open_ = false; }
    bool is_open() const { return open_; }
    const Box& close_box() const { return close_box_; }

    // Opens the panel and handles the input until the window is closed or `keep_running` returns false (sw::mod::running).
    bool run(std::function<bool()> keep_running = nullptr);

private:
    std::string title_;
    Container root_{false};
    Box close_box_;
    bool open_ = true;
    bool close_hover_ = false;
};

bool start_gdiplus();

}  // namespace sw::ui_kit
