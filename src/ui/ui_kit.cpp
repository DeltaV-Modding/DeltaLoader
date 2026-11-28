// ui_kit.cpp - windows of a mod (todo D6, REPORT 3.232). See sw/ui_kit.hpp.

#include "sw/ui/ui_kit.hpp"

#include <windows.h>
#include <objidl.h>   // IStream, PROPID: WIN32_LEAN_AND_MEAN leaves them out, gdiplus.h needs them

#include <algorithm>
#include <cstring>

#include <gdiplus.h>

#pragma comment(lib, "gdiplus.lib")

namespace sw::ui_kit {

using namespace Gdiplus;

namespace {

ULONG_PTR g_gdiplus = 0;

// the colours of the game's menus (the same as the mod handshake window)
const Color kCard(240, 31, 35, 38);
const Color kRule(255, 74, 80, 84);
const Color kBlue(255, 60, 145, 196);
const Color kBlueHover(255, 86, 170, 220);
const Color kOrange(255, 224, 112, 58);
const Color kText(255, 233, 238, 241);
const Color kTrack(255, 32, 32, 32);
const Color kOn(255, 55, 164, 55);
const Color kKnob(255, 130, 129, 129);

std::wstring wide(const std::string& s) {
    if (s.empty()) return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring w(static_cast<std::size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), n);
    return w;
}

void fill_round(Graphics& g, const Color& c, float x, float y, float w, float h, float r) {
    GraphicsPath p;
    const float d = r * 2;
    p.AddArc(x, y, d, d, 180, 90);
    p.AddArc(x + w - d, y, d, d, 270, 90);
    p.AddArc(x + w - d, y + h - d, d, d, 0, 90);
    p.AddArc(x, y + h - d, d, d, 90, 90);
    p.CloseFigure();
    SolidBrush b(c);
    g.FillPath(&b, &p);
}

// text width at a pixel size, measured without a Graphics of the final picture
float text_width(const std::string& t, float px) {
    static Bitmap* probe = new Bitmap(1, 1, PixelFormat32bppARGB);
    Graphics g(probe);
    FontFamily family(L"Segoe UI");
    Font font(&family, px, FontStyleRegular, UnitPixel);
    std::unique_ptr<StringFormat> fmt(StringFormat::GenericTypographic()->Clone());
    RectF out;
    const std::wstring w = wide(t);
    g.MeasureString(w.c_str(), -1, &font, PointF(0, 0), fmt.get(), &out);
    return out.Width;
}

void draw_text(Graphics& g, const std::string& t, float px, const Color& c, const Box& b, StringAlignment align) {
    FontFamily family(L"Segoe UI");
    Font font(&family, px, FontStyleRegular, UnitPixel);
    std::unique_ptr<StringFormat> fmt(StringFormat::GenericTypographic()->Clone());
    fmt->SetAlignment(align);
    fmt->SetLineAlignment(StringAlignmentCenter);
    fmt->SetFormatFlags(fmt->GetFormatFlags() | StringFormatFlagsNoWrap);
    fmt->SetTrimming(StringTrimmingEllipsisCharacter);
    SolidBrush brush(c);
    const std::wstring w = wide(t);
    g.DrawString(w.c_str(), -1, &font, RectF(b.x, b.y, b.w, b.h), fmt.get(), &brush);
}

class Label : public Widget {
public:
    Label(std::string t, bool heading) : text_(std::move(t)), heading_(heading) {}
    void measure(float s, float& w, float& h) const override {
        w = text_width(text_, px(s)) + 2;
        h = (heading_ ? 34 : 26) * s;
    }
    void draw(void* graphics, float s) const override {
        draw_text(*static_cast<Graphics*>(graphics), text_, px(s), heading_ ? kOrange : kText, box_, StringAlignmentNear);
    }

private:
    float px(float s) const { return (heading_ ? 19.0f : 16.0f) * s; }
    std::string text_;
    bool heading_;
};

class Button : public Widget {
public:
    Button(std::string t, std::function<void()> f) : text_(std::move(t)), fn_(std::move(f)) {}
    void measure(float s, float& w, float& h) const override {
        w = text_width(text_, 15 * s) + 40 * s;
        h = 38 * s;
    }
    bool click(double x, double y) override {
        if (!box_.contains(x, y)) return false;
        if (fn_) fn_();
        return true;
    }
    void draw(void* graphics, float s) const override {
        auto& g = *static_cast<Graphics*>(graphics);
        fill_round(g, hovered_ ? kBlueHover : kBlue, box_.x, box_.y + 2 * s, box_.w, box_.h - 4 * s, (box_.h - 4 * s) / 2);
        draw_text(g, text_, 15 * s, Color(255, 255, 255, 255), box_, StringAlignmentCenter);
    }

private:
    std::string text_;
    std::function<void()> fn_;
};

class Toggle : public Widget {
public:
    Toggle(std::string t, bool on, std::function<void(bool)> f) : text_(std::move(t)), on_(on), fn_(std::move(f)) {}
    void measure(float s, float& w, float& h) const override {
        w = 48 * s + 12 * s + text_width(text_, 16 * s) + 2;
        h = 34 * s;
    }
    bool click(double x, double y) override {
        if (!box_.contains(x, y)) return false;
        on_ = !on_;
        if (fn_) fn_(on_);
        return true;
    }
    void draw(void* graphics, float s) const override {
        auto& g = *static_cast<Graphics*>(graphics);
        const float tw = 48 * s, th = 24 * s, ty = box_.y + (box_.h - th) / 2;
        fill_round(g, on_ ? kOn : kTrack, box_.x, ty, tw, th, th / 2);
        SolidBrush knob(kKnob);
        const float k = 18 * s;
        g.FillEllipse(&knob, box_.x + (on_ ? tw - k - 3 * s : 3 * s), ty + 3 * s, k, k);
        Box text = box_;
        text.x += tw + 12 * s;
        text.w -= tw + 12 * s;
        draw_text(g, text_, 16 * s, kText, text, StringAlignmentNear);
    }

private:
    std::string text_;
    bool on_;
    std::function<void(bool)> fn_;
};

constexpr float kGap = 10;

}  // namespace

bool start_gdiplus() {
    if (g_gdiplus) return true;
    GdiplusStartupInput in;
    return GdiplusStartup(&g_gdiplus, &in, nullptr) == Ok;
}

// ---- Container ----
void Container::label(std::string text, bool heading) { children_.push_back(std::make_unique<Label>(std::move(text), heading)); }
void Container::button(std::string text, std::function<void()> on_click) {
    children_.push_back(std::make_unique<Button>(std::move(text), std::move(on_click)));
}
void Container::toggle(std::string text, bool on, std::function<void(bool)> on_change) {
    children_.push_back(std::make_unique<Toggle>(std::move(text), on, std::move(on_change)));
}
Container& Container::row() {
    children_.push_back(std::make_unique<Container>(true));
    return static_cast<Container&>(*children_.back());
}
Container& Container::column() {
    children_.push_back(std::make_unique<Container>(false));
    return static_cast<Container&>(*children_.back());
}

void Container::measure(float s, float& w, float& h) const {
    w = h = 0;
    for (std::size_t i = 0; i < children_.size(); ++i) {
        float cw = 0, ch = 0;
        children_[i]->measure(s, cw, ch);
        const float gap = i ? kGap * s : 0;
        if (horizontal_) {
            w += gap + cw;
            h = (std::max)(h, ch);
        } else {
            h += gap + ch;
            w = (std::max)(w, cw);
        }
    }
}

void Container::place(const Box& box, float s) {
    box_ = box;
    float at = horizontal_ ? box.x : box.y;
    for (auto& c : children_) {
        float cw = 0, ch = 0;
        c->measure(s, cw, ch);
        Box b = horizontal_ ? Box{at, box.y, cw, box.h} : Box{box.x, at, box.w, ch};
        c->place(b, s);
        at += (horizontal_ ? cw : ch) + kGap * s;
    }
}

bool Container::click(double x, double y) {
    for (auto& c : children_)
        if (c->click(x, y)) return true;
    return false;
}

bool Container::hover(double x, double y) {
    bool changed = false;
    for (auto& c : children_) changed = c->hover(x, y) || changed;
    return changed;
}

void Container::draw(void* graphics, float s) const {
    for (const auto& c : children_) c->draw(graphics, s);
}

// ---- Window ----
Window::Window(std::string title) : title_(std::move(title)) {}
Window::~Window() {
    if (sw::panel::is_open()) sw::panel::open(false);
}

sw::panel::Image Window::render(int width, int height) {
    sw::panel::Image out;
    if (width <= 0 || height <= 0 || !start_gdiplus()) return out;
    const float s = (std::max)(0.7f, (std::min)(height / 1080.0f, width / 1920.0f) * 1.05f);
    float cw = 0, ch = 0;
    root_.measure(s, cw, ch);
    const float pad = 28 * s, head = 56 * s;
    const float w = (std::min)(width - 40 * s, (std::max)(cw, text_width(title_, 22 * s) + 60 * s) + 2 * pad);
    const float h = (std::min)(height - 40 * s, ch + head + 2 * pad);
    const float x = (width - w) / 2, y = (height - h) / 2;
    root_.place(Box{x + pad, y + head + pad * 0.6f, w - 2 * pad, ch}, s);
    close_box_ = Box{x + w - 46 * s, y + 14 * s, 32 * s, 32 * s};

    Bitmap bmp(width, height, PixelFormat32bppARGB);
    {
        Graphics g(&bmp);
        g.SetSmoothingMode(SmoothingModeAntiAlias);
        g.SetTextRenderingHint(TextRenderingHintAntiAliasGridFit);
        g.Clear(Color(150, 10, 12, 14));
        fill_round(g, kCard, x, y, w, h, 14 * s);
        draw_text(g, title_, 22 * s, kText, Box{x + pad, y + 10 * s, w - 2 * pad - 40 * s, 40 * s}, StringAlignmentNear);
        SolidBrush rule(kRule);
        g.FillRectangle(&rule, x + pad, y + head, w - 2 * pad, 1.5f * s);
        SolidBrush close(close_hover_ ? kBlueHover : kBlue);
        g.FillEllipse(&close, close_box_.x, close_box_.y, close_box_.w, close_box_.h);
        Pen pen(Color(255, 255, 255, 255), 2.2f * s);
        const float c = close_box_.w * 0.32f, cx = close_box_.x + close_box_.w / 2, cy = close_box_.y + close_box_.h / 2;
        g.DrawLine(&pen, cx - c, cy - c, cx + c, cy + c);
        g.DrawLine(&pen, cx + c, cy - c, cx - c, cy + c);
        root_.draw(&g, s);
    }
    BitmapData data;
    Gdiplus::Rect all(0, 0, width, height);
    if (bmp.LockBits(&all, ImageLockModeRead, PixelFormat32bppARGB, &data) != Ok) return out;
    out.width = width;
    out.height = height;
    out.pixels.resize(static_cast<std::size_t>(width) * height);
    for (int row = 0; row < height; ++row)
        std::memcpy(out.pixels.data() + static_cast<std::size_t>(row) * width,
                    static_cast<const std::uint8_t*>(data.Scan0) + static_cast<std::ptrdiff_t>(row) * data.Stride, width * 4);
    bmp.UnlockBits(&data);
    return out;
}

bool Window::click(double x, double y) {
    if (close_box_.contains(x, y)) {
        open_ = false;
        return true;
    }
    return root_.click(x, y);
}

bool Window::hover(double x, double y) {
    const bool was = close_hover_;
    close_hover_ = close_box_.contains(x, y);
    return root_.hover(x, y) || was != close_hover_;
}

bool Window::run(std::function<bool()> keep_running) {
    if (!start_gdiplus() || !sw::panel::start()) return false;
    open_ = true;
    sw::panel::open(true);
    int last_w = 0, last_h = 0;
    bool dirty = true;
    for (int frame = 0; open_; ++frame) {
        if (keep_running && !keep_running()) break;
        int w = 0, h = 0;
        if (sw::panel::window_size(w, h) && (dirty || w != last_w || h != last_h)) {
            auto img = render(w, h);
            if (img.width > 0) sw::panel::set_image(std::move(img));
            last_w = w;
            last_h = h;
            dirty = false;
        }
        for (const auto& e : sw::panel::take_events()) {
            using K = sw::panel::Event::Kind;
            if (e.kind == K::move) dirty = hover(e.x, e.y) || dirty;
            else if (e.kind == K::button && e.key == 0 && e.action == 0) {
                double x = 0, y = 0;
                sw::panel::pointer(x, y);
                dirty = click(x, y) || dirty;
            } else if (e.kind == K::key && e.action == 1 && e.key == 256) {
                open_ = false;   // Escape
            }
        }
        if (frame > 30 && !sw::panel::is_open()) break;   // the panel closed itself (it could not draw)
        Sleep(16);
    }
    sw::panel::open(false);
    open_ = false;
    return true;
}

}  // namespace sw::ui_kit
