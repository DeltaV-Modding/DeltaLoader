#include "sw/ui/panel.hpp"

#include "sw/core/hook.hpp"
#include "sw/ui/input.hpp"
#include "sw/render/render.hpp"
#include "sw/core/runtime.hpp"

#include <windows.h>
#include <GL/gl.h>

#include <atomic>
#include <chrono>
#include <cstring>
#include <deque>
#include <memory>
#include <mutex>
#include <string>

#pragma comment(lib, "opengl32.lib")

namespace sw::panel {

// ---------------------------------------------------------------------------
// GL beyond 1.1 (from the context that is current)

namespace {

using GLchar = char;
using GLsizeiptr = std::ptrdiff_t;
constexpr GLenum kFragmentShader = 0x8B30, kVertexShader = 0x8B31, kCompileStatus = 0x8B81, kLinkStatus = 0x8B82;
constexpr GLenum kArrayBuffer = 0x8892, kStreamDraw = 0x88E0, kTexture0 = 0x84C0, kFramebuffer = 0x8D40;
constexpr GLenum kCurrentProgram = 0x8B8D, kVertexArrayBinding = 0x85B5, kArrayBufferBinding = 0x8894;
constexpr GLenum kActiveTexture = 0x84E0, kDrawFramebufferBinding = 0x8CA6, kSamplerBinding = 0x8919;
constexpr GLenum kFramebufferSrgb = 0x8DB9, kBgra = 0x80E1, kClampToEdge = 0x812F;
constexpr GLenum kBlendSrcRgb = 0x80C9, kBlendDstRgb = 0x80C8, kBlendSrcAlpha = 0x80CB, kBlendDstAlpha = 0x80CA;
constexpr GLenum kBlendEquationRgb = 0x8009, kBlendEquationAlpha = 0x883D, kFuncAdd = 0x8006, kUnpackRowLength = 0x0CF2;

struct Gl {
    GLuint(APIENTRY* CreateShader)(GLenum);
    void(APIENTRY* ShaderSource)(GLuint, GLsizei, const GLchar* const*, const GLint*);
    void(APIENTRY* CompileShader)(GLuint);
    void(APIENTRY* GetShaderiv)(GLuint, GLenum, GLint*);
    GLuint(APIENTRY* CreateProgram)();
    void(APIENTRY* AttachShader)(GLuint, GLuint);
    void(APIENTRY* LinkProgram)(GLuint);
    void(APIENTRY* GetProgramiv)(GLuint, GLenum, GLint*);
    void(APIENTRY* DeleteShader)(GLuint);
    void(APIENTRY* DeleteProgram)(GLuint);
    void(APIENTRY* UseProgram)(GLuint);
    GLint(APIENTRY* GetUniformLocation)(GLuint, const GLchar*);
    void(APIENTRY* Uniform2f)(GLint, GLfloat, GLfloat);
    void(APIENTRY* Uniform1i)(GLint, GLint);
    void(APIENTRY* Uniform1f)(GLint, GLfloat);
    void(APIENTRY* GenVertexArrays)(GLsizei, GLuint*);
    void(APIENTRY* BindVertexArray)(GLuint);
    void(APIENTRY* DeleteVertexArrays)(GLsizei, const GLuint*);
    void(APIENTRY* GenBuffers)(GLsizei, GLuint*);
    void(APIENTRY* BindBuffer)(GLenum, GLuint);
    void(APIENTRY* BufferData)(GLenum, GLsizeiptr, const void*, GLenum);
    void(APIENTRY* DeleteBuffers)(GLsizei, const GLuint*);
    void(APIENTRY* VertexAttribPointer)(GLuint, GLint, GLenum, GLboolean, GLsizei, const void*);
    void(APIENTRY* EnableVertexAttribArray)(GLuint);
    void(APIENTRY* ActiveTexture)(GLenum);
    void(APIENTRY* BindFramebuffer)(GLenum, GLuint);
    void(APIENTRY* BindSampler)(GLuint, GLuint);
    void(APIENTRY* BlendFuncSeparate)(GLenum, GLenum, GLenum, GLenum);
    void(APIENTRY* BlendEquationSeparate)(GLenum, GLenum);
};

template <typename T>
bool load(T& fn, const char* name) {
    PROC p = wglGetProcAddress(name);
    // some drivers return small numbers instead of null for missing entries
    if (reinterpret_cast<std::uintptr_t>(p) <= 3 || reinterpret_cast<std::intptr_t>(p) == -1) return false;
    fn = reinterpret_cast<T>(p);
    return true;
}

bool load_gl(Gl& g) {
    return load(g.CreateShader, "glCreateShader") && load(g.ShaderSource, "glShaderSource") &&
           load(g.CompileShader, "glCompileShader") && load(g.GetShaderiv, "glGetShaderiv") &&
           load(g.CreateProgram, "glCreateProgram") && load(g.AttachShader, "glAttachShader") &&
           load(g.LinkProgram, "glLinkProgram") && load(g.GetProgramiv, "glGetProgramiv") &&
           load(g.DeleteShader, "glDeleteShader") && load(g.DeleteProgram, "glDeleteProgram") &&
           load(g.UseProgram, "glUseProgram") && load(g.GetUniformLocation, "glGetUniformLocation") &&
           load(g.Uniform2f, "glUniform2f") && load(g.Uniform1i, "glUniform1i") && load(g.Uniform1f, "glUniform1f") &&
           load(g.GenVertexArrays, "glGenVertexArrays") && load(g.BindVertexArray, "glBindVertexArray") &&
           load(g.DeleteVertexArrays, "glDeleteVertexArrays") && load(g.GenBuffers, "glGenBuffers") &&
           load(g.BindBuffer, "glBindBuffer") && load(g.BufferData, "glBufferData") &&
           load(g.DeleteBuffers, "glDeleteBuffers") && load(g.VertexAttribPointer, "glVertexAttribPointer") &&
           load(g.EnableVertexAttribArray, "glEnableVertexAttribArray") && load(g.ActiveTexture, "glActiveTexture") &&
           load(g.BindFramebuffer, "glBindFramebuffer") && load(g.BindSampler, "glBindSampler") &&
           load(g.BlendFuncSeparate, "glBlendFuncSeparate") && load(g.BlendEquationSeparate, "glBlendEquationSeparate");
}

const char* kVertexSource = R"(#version 330
layout(location = 0) in vec2 a_pos;
layout(location = 1) in vec2 a_uv;
uniform vec2 u_screen;
out vec2 v_uv;
void main() {
    v_uv = a_uv;
    gl_Position = vec4(a_pos.x / u_screen.x * 2.0 - 1.0, 1.0 - a_pos.y / u_screen.y * 2.0, 0.0, 1.0);
}
)";

const char* kFragmentSource = R"(#version 330
in vec2 v_uv;
uniform sampler2D u_tex;
uniform float u_alpha;
out vec4 o_color;
void main() {
    vec4 c = texture(u_tex, v_uv);
    o_color = vec4(c.rgb, c.a * u_alpha);
}
)";

// The GL objects of one context.
struct GlObjects {
    bool ok = false, failed = false;
    Gl gl{};
    GLuint program = 0, vao = 0, vbo = 0, tex = 0, pointer_tex = 0;
    GLint u_screen = -1, u_tex = -1, u_alpha = -1;
    std::uint64_t image_version = ~0ull;
    int tex_w = 0, tex_h = 0;
};
GlObjects g_gl;
const char* g_gl_error = "";   // why the GL objects could not be made

GLuint compile(Gl& g, GLenum kind, const char* source) {
    GLuint s = g.CreateShader(kind);
    g.ShaderSource(s, 1, &source, nullptr);
    g.CompileShader(s);
    GLint ok = 0;
    g.GetShaderiv(s, kCompileStatus, &ok);
    if (!ok) {
        g.DeleteShader(s);
        return 0;
    }
    return s;
}

// A 24 x 24 arrow: white with a dark border.
void pointer_pixels(std::uint32_t* px) {
    for (int y = 0; y < 24; ++y)
        for (int x = 0; x < 24; ++x) {
            // the arrow is the region x <= y*0.6 and y <= 18 - but cut on the lower right
            const bool inside = x <= y * 0.62 + 0.5 && y <= 19 && !(y > 13 && x > 19 - y + 5);
            const bool edge = inside && (x == 0 || x >= y * 0.62 - 0.6 || y == 19 || (y > 13 && x >= 19 - y + 4));
            px[y * 24 + x] = !inside ? 0u : (edge ? 0xff101418u : 0xfff4f6f8u);
        }
}

bool ensure_gl() {
    auto& o = g_gl;
    if (o.ok) return true;
    if (o.failed) return false;
    if (!wglGetCurrentContext()) {
        g_gl_error = "no GL context on this thread";
        return false;
    }
    if (!load_gl(o.gl)) {
        g_gl_error = "a GL 3.3 function is missing";
        o.failed = true;
        return false;
    }
    auto& g = o.gl;
    const GLuint vs = compile(g, kVertexShader, kVertexSource), fs = compile(g, kFragmentShader, kFragmentSource);
    if (!vs || !fs) {
        g_gl_error = "the shader does not compile";
        o.failed = true;
        return false;
    }
    o.program = g.CreateProgram();
    g.AttachShader(o.program, vs);
    g.AttachShader(o.program, fs);
    g.LinkProgram(o.program);
    g.DeleteShader(vs);
    g.DeleteShader(fs);
    GLint linked = 0;
    g.GetProgramiv(o.program, kLinkStatus, &linked);
    if (!linked) {
        g_gl_error = "the program does not link";
        g.DeleteProgram(o.program);
        o.program = 0;
        o.failed = true;
        return false;
    }
    o.u_screen = g.GetUniformLocation(o.program, "u_screen");
    o.u_tex = g.GetUniformLocation(o.program, "u_tex");
    o.u_alpha = g.GetUniformLocation(o.program, "u_alpha");
    g.GenVertexArrays(1, &o.vao);
    g.GenBuffers(1, &o.vbo);
    glGenTextures(1, &o.tex);
    glGenTextures(1, &o.pointer_tex);
    std::uint32_t arrow[24 * 24];
    pointer_pixels(arrow);
    GLint prev_tex = 0;
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &prev_tex);
    glBindTexture(GL_TEXTURE_2D, o.pointer_tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 24, 24, 0, kBgra, GL_UNSIGNED_BYTE, arrow);
    glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(prev_tex));
    o.ok = true;
    return true;
}

// Everything draw_now changes, and back.
struct SavedState {
    GLint program, vao, array_buffer, active_texture, texture, sampler, framebuffer, viewport[4], unpack_row;
    GLint blend_src_rgb, blend_dst_rgb, blend_src_a, blend_dst_a, blend_eq_rgb, blend_eq_a;
    GLboolean blend, depth, cull, scissor, stencil, srgb, color_mask[4];
};

void save(Gl& g, SavedState& s) {
    glGetIntegerv(kCurrentProgram, &s.program);
    glGetIntegerv(kVertexArrayBinding, &s.vao);
    glGetIntegerv(kArrayBufferBinding, &s.array_buffer);
    glGetIntegerv(kActiveTexture, &s.active_texture);
    g.ActiveTexture(kTexture0);
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &s.texture);
    glGetIntegerv(kSamplerBinding, &s.sampler);
    glGetIntegerv(kDrawFramebufferBinding, &s.framebuffer);
    glGetIntegerv(GL_VIEWPORT, s.viewport);
    glGetIntegerv(kUnpackRowLength, &s.unpack_row);
    glGetIntegerv(kBlendSrcRgb, &s.blend_src_rgb);
    glGetIntegerv(kBlendDstRgb, &s.blend_dst_rgb);
    glGetIntegerv(kBlendSrcAlpha, &s.blend_src_a);
    glGetIntegerv(kBlendDstAlpha, &s.blend_dst_a);
    glGetIntegerv(kBlendEquationRgb, &s.blend_eq_rgb);
    glGetIntegerv(kBlendEquationAlpha, &s.blend_eq_a);
    glGetBooleanv(GL_COLOR_WRITEMASK, s.color_mask);
    s.blend = glIsEnabled(GL_BLEND);
    s.depth = glIsEnabled(GL_DEPTH_TEST);
    s.cull = glIsEnabled(GL_CULL_FACE);
    s.scissor = glIsEnabled(GL_SCISSOR_TEST);
    s.stencil = glIsEnabled(GL_STENCIL_TEST);
    s.srgb = glIsEnabled(kFramebufferSrgb);
}

void set_enabled(GLenum cap, GLboolean on) {
    if (on) glEnable(cap);
    else glDisable(cap);
}

void restore(Gl& g, const SavedState& s) {
    g.UseProgram(static_cast<GLuint>(s.program));
    g.BindVertexArray(static_cast<GLuint>(s.vao));
    g.BindBuffer(kArrayBuffer, static_cast<GLuint>(s.array_buffer));
    g.ActiveTexture(kTexture0);
    glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(s.texture));
    g.BindSampler(0, static_cast<GLuint>(s.sampler));
    g.ActiveTexture(static_cast<GLenum>(s.active_texture));
    g.BindFramebuffer(kFramebuffer, static_cast<GLuint>(s.framebuffer));
    glViewport(s.viewport[0], s.viewport[1], s.viewport[2], s.viewport[3]);
    glPixelStorei(kUnpackRowLength, s.unpack_row);
    g.BlendFuncSeparate(static_cast<GLenum>(s.blend_src_rgb), static_cast<GLenum>(s.blend_dst_rgb),
                        static_cast<GLenum>(s.blend_src_a), static_cast<GLenum>(s.blend_dst_a));
    g.BlendEquationSeparate(static_cast<GLenum>(s.blend_eq_rgb), static_cast<GLenum>(s.blend_eq_a));
    glColorMask(s.color_mask[0], s.color_mask[1], s.color_mask[2], s.color_mask[3]);
    set_enabled(GL_BLEND, s.blend);
    set_enabled(GL_DEPTH_TEST, s.depth);
    set_enabled(GL_CULL_FACE, s.cull);
    set_enabled(GL_SCISSOR_TEST, s.scissor);
    set_enabled(GL_STENCIL_TEST, s.stencil);
    set_enabled(kFramebufferSrgb, s.srgb);
}

void quad(float* v, float x0, float y0, float x1, float y1) {
    const float q[24] = {x0, y0, 0, 0, x1, y0, 1, 0, x1, y1, 1, 1, x0, y0, 0, 0, x1, y1, 1, 1, x0, y1, 0, 1};
    std::memcpy(v, q, sizeof(q));
}

}  // namespace

bool draw_now(const Image& image, int width, int height, double px, double py, float alpha, unsigned framebuffer) {
    if (width <= 0 || height <= 0 || !ensure_gl()) return false;
    auto& o = g_gl;
    auto& g = o.gl;
    SavedState s{};
    save(g, s);

    g.BindFramebuffer(kFramebuffer, framebuffer);
    glViewport(0, 0, width, height);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_STENCIL_TEST);
    glDisable(kFramebufferSrgb);   // the picture is in display colours already
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glEnable(GL_BLEND);
    g.BlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ZERO, GL_ONE);   // keep the alpha of the frame
    g.BlendEquationSeparate(kFuncAdd, kFuncAdd);
    g.UseProgram(o.program);
    g.Uniform2f(o.u_screen, static_cast<float>(width), static_cast<float>(height));
    g.Uniform1i(o.u_tex, 0);
    g.ActiveTexture(kTexture0);
    g.BindSampler(0, 0);
    g.BindVertexArray(o.vao);
    g.BindBuffer(kArrayBuffer, o.vbo);
    g.EnableVertexAttribArray(0);
    g.EnableVertexAttribArray(1);
    g.VertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 16, reinterpret_cast<const void*>(0));
    g.VertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 16, reinterpret_cast<const void*>(8));

    float v[24];
    if (image.width > 0 && image.height > 0 && image.pixels.size() == static_cast<std::size_t>(image.width) * image.height) {
        glBindTexture(GL_TEXTURE_2D, o.tex);
        // a picture without a serial (tests) is uploaded every time
        const std::uint64_t version = image.serial;
        if (version == 0 || version != o.image_version) {
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, kClampToEdge);
            glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, kClampToEdge);
            glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
            glPixelStorei(kUnpackRowLength, 0);
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, image.width, image.height, 0, kBgra, GL_UNSIGNED_BYTE, image.pixels.data());
            o.image_version = version;
        }
        g.Uniform1f(o.u_alpha, alpha);
        quad(v, 0, 0, static_cast<float>(width), static_cast<float>(height));
        g.BufferData(kArrayBuffer, sizeof(v), v, kStreamDraw);
        glDrawArrays(GL_TRIANGLES, 0, 6);
    }
    // the pointer, its tip at (px, py)
    glBindTexture(GL_TEXTURE_2D, o.pointer_tex);
    g.Uniform1f(o.u_alpha, alpha);
    const float scale = height >= 1400 ? 1.5f : 1.0f;
    quad(v, static_cast<float>(px), static_cast<float>(py), static_cast<float>(px) + 24 * scale, static_cast<float>(py) + 24 * scale);
    g.BufferData(kArrayBuffer, sizeof(v), v, kStreamDraw);
    glDrawArrays(GL_TRIANGLES, 0, 6);

    restore(g, s);
    return true;
}

void release_gl() {
    auto& o = g_gl;
    if (o.ok && wglGetCurrentContext()) {
        glDeleteTextures(1, &o.tex);
        glDeleteTextures(1, &o.pointer_tex);
        o.gl.DeleteBuffers(1, &o.vbo);
        o.gl.DeleteVertexArrays(1, &o.vao);
        o.gl.DeleteProgram(o.program);
    }
    o = GlObjects{};
}

// ---------------------------------------------------------------------------
// The input of the game while the panel is open

namespace {

using KeyFn = void (*)(void*, int, int, int, int);
using CharFn = void (*)(void*, unsigned);
using CursorFn = void (*)(void*, double, double);
using ButtonFn = void (*)(void*, int, int, int);
using ScrollFn = void (*)(void*, double, double);

struct Saved {
    void* window = nullptr;
    void* key = nullptr;
    void* chr = nullptr;
    void* cursor = nullptr;
    void* button = nullptr;
    void* scroll = nullptr;
};

std::mutex g_mutex;   // events, pointer, image
Saved g_saved;
std::deque<Event> g_events;
double g_px = 0, g_py = 0;             // the pointer
double g_last_x = 0, g_last_y = 0;     // the last cursor position GLFW gave
bool g_have_last = false;
std::atomic<int> g_in_flight{0};
std::atomic<bool> g_open{false};       // in effect
std::atomic<int> g_request{-1};        // -1 none, 0 close, 1 open
std::atomic<long long> g_opened_at{0};
double g_fade = 0.12;
std::shared_ptr<const Image> g_shared;   // what the render thread draws
std::atomic<std::uint64_t> g_serial{0};
bool g_started = false;
std::atomic<std::uint64_t> g_polls{0}, g_frames{0}, g_drawn{0}, g_failed{0};
std::atomic<void*> g_window{nullptr};   // the GLFW window, as the frame end gets it
std::atomic<const char*> g_last_error{""};

template <typename T>
T* slot(void* window, std::size_t off) {
    return reinterpret_cast<T*>(static_cast<std::uint8_t*>(window) + off);
}

void push(const Event& e) {
    std::lock_guard<std::mutex> lock(g_mutex);
    g_events.push_back(e);
    while (g_events.size() > 256) g_events.pop_front();
}

bool client_size(void* window, int& w, int& h);

struct InFlight {
    InFlight() { g_in_flight.fetch_add(1); }
    ~InFlight() { g_in_flight.fetch_sub(1); }
};

void cb_key(void*, int key, int, int action, int mods) {
    InFlight f;
    Event e;
    e.kind = Event::Kind::key;
    e.key = key;
    e.action = action;
    e.mods = mods;
    push(e);
}

void cb_char(void*, unsigned codepoint) {
    InFlight f;
    Event e;
    e.kind = Event::Kind::character;
    e.codepoint = codepoint;
    push(e);
}

void cb_cursor(void* window, double x, double y) {
    InFlight f;
    int w = 0, h = 0;
    client_size(window, w, h);
    Event e;
    e.kind = Event::Kind::move;
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        if (g_have_last) {
            g_px += x - g_last_x;
            g_py += y - g_last_y;
        }
        g_last_x = x;
        g_last_y = y;
        g_have_last = true;
        if (w > 0 && h > 0) {
            g_px = g_px < 0 ? 0 : (g_px > w - 1 ? w - 1 : g_px);
            g_py = g_py < 0 ? 0 : (g_py > h - 1 ? h - 1 : g_py);
        }
        e.x = g_px;
        e.y = g_py;
    }
    push(e);
}

void cb_button(void*, int button, int action, int mods) {
    InFlight f;
    Event e;
    e.kind = Event::Kind::button;
    e.key = button;
    e.action = action;
    e.mods = mods;
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        e.x = g_px;
        e.y = g_py;
    }
    push(e);
}

void cb_scroll(void*, double x, double y) {
    InFlight f;
    Event e;
    e.kind = Event::Kind::scroll;
    e.x = x;
    e.y = y;
    push(e);
}

bool client_size(void* window, int& w, int& h) {
    if (!window) return false;
    HWND hwnd = *slot<HWND>(window, kOffWindowHwnd);
    RECT r{};
    if (!hwnd || !IsWindow(hwnd) || !GetClientRect(hwnd, &r)) return false;
    w = r.right - r.left;
    h = r.bottom - r.top;
    return w > 0 && h > 0;
}

void cb_key(void*, int key, int, int action, int mods);

// A GLFW window of the game: its key callback is the game's own (or the panel's while open).
// The frame end (sw/render.hpp) hands over the window it presents; sw::input::glfw_window() reads a
// GLFW global with a cross-check that did not hold in the game (3.156b), so it is only the fallback.
bool plausible_window(void* window) {
    if (!window) return false;
    auto& rt = sw::Runtime::get();
    void* const* key = slot<void*>(window, kOffCallbackKey);
    if (!rt.readable(key, sizeof(void*))) return false;
    const void* game_key = rt.at_rva(sw::input::kKeyCallbackRva);
    return *key == game_key || *key == reinterpret_cast<void*>(&cb_key);
}

void* current_window() {
    void* w = g_window.load();
    if (plausible_window(w)) return w;
    w = sw::input::glfw_window();
    return plausible_window(w) ? w : nullptr;
}

// The poll of the game's events (main thread), before GLFW dispatches them.
void on_poll(void*, void*) {
    g_polls.fetch_add(1);
    if (g_request.load() < 0) return;
    void* window = current_window();
    if (!window) {
        g_last_error.store(g_window.load() ? "the window's key callback is not the game's" : "no GLFW window yet (no frame end)");
        return;   // the request stays until there is one
    }
    const int req = g_request.exchange(-1);
    if (req == 1 && !g_open.load()) {
        if (swap_callbacks(window, true)) {
            int w = 0, h = 0;
            client_size(window, w, h);
            std::lock_guard<std::mutex> lock(g_mutex);
            g_px = w / 2.0;
            g_py = h / 2.0;
            g_have_last = false;
            g_events.clear();
        }
    } else if (req == 0 && g_open.load()) {
        swap_callbacks(window, false);
    }
}

void on_frame(void* window, void*) {
    g_frames.fetch_add(1);
    if (window && window != g_window.load()) g_window.store(window);
    if (!g_open.load()) return;
    std::shared_ptr<const Image> img;
    double px, py;
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        img = g_shared;
        px = g_px;
        py = g_py;
    }
    int w = 0, h = 0;
    if (!client_size(window ? window : current_window(), w, h)) {
        g_last_error.store("no window size");
        return;
    }
    const double t = (GetTickCount64() - g_opened_at.load()) / 1000.0;
    const float alpha = g_fade > 0 ? static_cast<float>(t / g_fade < 1 ? t / g_fade : 1) : 1.0f;
    static const Image empty;
    if (draw_now(img ? *img : empty, w, h, px, py, alpha)) {
        g_drawn.fetch_add(1);
    } else {
        // nothing on the screen: give the game its input back at once
        g_failed.fetch_add(1);
        g_last_error.store(*g_gl_error ? g_gl_error : "draw failed");
        g_request.store(0);
    }
}

}  // namespace

bool swap_callbacks(void* window, bool to_panel) {
    if (!window) return false;
    auto& rt = sw::Runtime::get();
    if (!rt.readable(slot<void>(window, kOffWindowMouseButtons), kOffCallbackChar + 8 - kOffWindowMouseButtons)) return false;
    void** key = slot<void*>(window, kOffCallbackKey);
    void** chr = slot<void*>(window, kOffCallbackChar);
    void** cursor = slot<void*>(window, kOffCallbackCursor);
    void** button = slot<void*>(window, kOffCallbackMouseButton);
    void** scroll = slot<void*>(window, kOffCallbackScroll);
    if (to_panel) {
        if (g_open.load()) return true;
        // release to the game what GLFW holds as pressed, so nothing keeps walking / firing
        const auto* keys = slot<std::uint8_t>(window, kOffWindowKeys);
        if (*key)
            for (int k = 32; k <= kGlfwKeyLast; ++k)
                if (keys[k] == 1) reinterpret_cast<KeyFn>(*key)(window, k, 0, 0, 0);
        const auto* buttons = slot<std::uint8_t>(window, kOffWindowMouseButtons);
        if (*button)
            for (int b = 0; b < 8; ++b)
                if (buttons[b] == 1) reinterpret_cast<ButtonFn>(*button)(window, b, 0, 0);
        g_saved = {window, *key, *chr, *cursor, *button, *scroll};
        *key = reinterpret_cast<void*>(&cb_key);
        *chr = reinterpret_cast<void*>(&cb_char);
        *cursor = reinterpret_cast<void*>(&cb_cursor);
        *button = reinterpret_cast<void*>(&cb_button);
        *scroll = reinterpret_cast<void*>(&cb_scroll);
        g_opened_at.store(static_cast<long long>(GetTickCount64()));
        g_open.store(true);
        return true;
    }
    if (!g_open.load() || g_saved.window != window) return false;
    *key = g_saved.key;
    *chr = g_saved.chr;
    *cursor = g_saved.cursor;
    *button = g_saved.button;
    *scroll = g_saved.scroll;
    g_open.store(false);
    return true;
}

bool start() {
    if (g_started) return true;
#if defined(_WIN64)
    if (!sw::render::watch() || !sw::input::watch()) return false;
    const auto* poll = static_cast<const std::uint8_t*>(sw::Runtime::get().at_rva(kRvaGlfwPollEvents));
    if (!poll || !sw::Runtime::get().is_function_start(reinterpret_cast<std::uintptr_t>(poll))) return false;
    std::string error;
    if (sw::Runtime::get().hook_rva(kRvaGlfwPollEvents, &on_poll, nullptr, error) != sw::HookStatus::ok) return false;
    if (!sw::render::on_frame_end(&on_frame, nullptr)) return false;
    g_started = true;
    return true;
#else
    return false;
#endif
}

void stop() {
    if (g_open.load()) {
        // the poll may not come again before the unload: put the callbacks back from here (8-byte stores)
        void* window = g_saved.window;
        if (window) swap_callbacks(window, false);
    }
    g_request.store(-1);
    for (int i = 0; i < 100 && g_in_flight.load() > 0; ++i) Sleep(5);
    Sleep(20);
}

void open(bool yes) { g_request.store(yes ? 1 : 0); }

bool is_open() { return g_open.load(); }

void set_image(Image image) {
    image.serial = g_serial.fetch_add(1) + 1;
    auto shared = std::make_shared<const Image>(std::move(image));
    std::lock_guard<std::mutex> lock(g_mutex);
    g_shared = std::move(shared);
}

void set_fade(double seconds) { g_fade = seconds < 0 ? 0 : seconds; }

bool window_size(int& width, int& height) { return client_size(current_window(), width, height); }

void pointer(double& x, double& y) {
    std::lock_guard<std::mutex> lock(g_mutex);
    x = g_px;
    y = g_py;
}

Stats stats() {
    Stats s;
    s.polls = g_polls.load();
    s.frames = g_frames.load();
    s.drawn = g_drawn.load();
    s.failed = g_failed.load();
    s.last_error = g_last_error.load();
    return s;
}

std::vector<Event> take_events() {
    std::lock_guard<std::mutex> lock(g_mutex);
    std::vector<Event> out(g_events.begin(), g_events.end());
    g_events.clear();
    return out;
}

}  // namespace sw::panel
