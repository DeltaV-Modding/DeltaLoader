#include "sw/render/render.hpp"

#include "sw/core/hook.hpp"
#include "sw/core/runtime.hpp"

#include <windows.h>
#include <GL/gl.h>

#include <atomic>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

#pragma comment(lib, "opengl32.lib")

namespace sw::render {

#if defined(_WIN64)
void textures_frame_end();   // the texture uniforms, at the frame end (below)
#endif

namespace {

struct Cb {
    FrameCallback fn;
    void* user;
};

std::mutex g_mutex;
std::vector<Cb> g_callbacks;
std::atomic<std::uint64_t> g_frames{0};
std::atomic<std::uintptr_t> g_window{0};
std::atomic<long long> g_last_qpc{0};
std::atomic<long long> g_last_tick{0};
std::atomic<double> g_frame_ms{0};
bool g_watching = false;

const GlEntry* find_entry(const char* name) {
    if (!name) return nullptr;
    for (std::size_t i = 0; i < kGlEntryCount; ++i)
        if (std::strcmp(kGlEntries[i].name, name) == 0) return &kGlEntries[i];
    return nullptr;
}

std::mutex g_target_mutex;
std::vector<std::uintptr_t> g_targets;
std::atomic<std::uintptr_t> g_graphics{0};
std::atomic<std::uintptr_t> g_renderer{0};
bool g_watching_renderer = false;
bool g_watching_targets = false;
bool g_watching_view = false;

#if defined(_WIN64)
// The hook on the swap of the window: count the frame, call the callbacks, then the game swaps.
void on_swap(void* self, void*) {
    g_window.store(reinterpret_cast<std::uintptr_t>(self), std::memory_order_relaxed);
    g_frames.fetch_add(1, std::memory_order_relaxed);
    g_last_tick.store(static_cast<long long>(GetTickCount64()), std::memory_order_relaxed);
    LARGE_INTEGER now, freq;
    QueryPerformanceCounter(&now);
    QueryPerformanceFrequency(&freq);
    const long long prev = g_last_qpc.exchange(now.QuadPart);
    if (prev) g_frame_ms.store(static_cast<double>(now.QuadPart - prev) * 1000.0 / static_cast<double>(freq.QuadPart));
    std::vector<Cb> copy;
    {
        std::lock_guard<std::mutex> lock(g_mutex);
        copy = g_callbacks;
    }
    for (const Cb& c : copy) c.fn(self, c.user);
    textures_frame_end();   // the texture uniforms (render thread, context current)
}

template <typename T>
bool read_at(std::uintptr_t address, T& value) {
    if (!address || !sw::Runtime::get().readable(reinterpret_cast<const void*>(address), sizeof(T))) return false;
    std::memcpy(&value, reinterpret_cast<const void*>(address), sizeof(T));
    return true;
}

int kind_of_vtable(std::uintptr_t vtable) {
    auto& rt = sw::Runtime::get();
    const std::uint32_t list[4] = {kVtableTarget, kVtableTargetMultiple, kVtableTargetMultisample, kVtableTargetMipmapped};
    for (int i = 0; i < 4; ++i)
        if (vtable == reinterpret_cast<std::uintptr_t>(rt.at_rva(list[i]))) return i;
    return -1;
}

void on_target_create(void* self, void*) {
    const auto a = reinterpret_cast<std::uintptr_t>(self);
    std::uintptr_t vtable = 0;
    if (!read_at(a, vtable) || kind_of_vtable(vtable) < 0) return;
    std::lock_guard<std::mutex> lock(g_target_mutex);
    for (std::uintptr_t x : g_targets)
        if (x == a) return;
    g_targets.push_back(a);
}

void on_target_delete(void* self, void*) {
    const auto a = reinterpret_cast<std::uintptr_t>(self);
    std::lock_guard<std::mutex> lock(g_target_mutex);
    for (std::size_t i = 0; i < g_targets.size(); ++i)
        if (g_targets[i] == a) {
            g_targets.erase(g_targets.begin() + static_cast<std::ptrdiff_t>(i));
            return;
        }
}

void on_view_update(void* self, void*) { g_graphics.store(reinterpret_cast<std::uintptr_t>(self)); }
void on_frame_function(void* self, void*) { g_renderer.store(reinterpret_cast<std::uintptr_t>(self), std::memory_order_relaxed); }
#endif

}  // namespace

#if defined(_WIN64)

bool read_target(std::uintptr_t address, TargetInfo& out) {
    std::uintptr_t vtable = 0;
    if (!read_at(address, vtable)) return false;
    const int k = kind_of_vtable(vtable);
    if (k < 0) return false;
    TargetInfo t;
    t.address = address;
    t.kind = static_cast<TargetKind>(k);
    std::int32_t v = 0;
    if (!read_at(address + kOffTargetFbo, t.fbo) || !read_at(address + kOffTargetWidth, t.width) ||
        !read_at(address + kOffTargetHeight, t.height))
        return false;
    if (t.kind == TargetKind::multiple) {
        std::uintptr_t ring = 0;
        std::uint32_t cap = 0, head = 0, count = 0;
        read_at(address + kOffTargetMultipleColors, ring);
        read_at(address + kOffTargetMultipleCapacity, cap);
        read_at(address + kOffTargetMultipleHead, head);
        read_at(address + kOffTargetMultipleCount, count);
        t.attachments = static_cast<int>(count);
        if (ring && cap && count && count <= 16) {
            for (std::uint32_t i = 0; i < count; ++i) {
                std::uint32_t e[3] = {};
                if (!read_at(ring + static_cast<std::uintptr_t>((head + i) % cap) * 12, e)) break;
                t.colors.push_back({e[0], static_cast<int>(e[1]), static_cast<TargetFormat>(e[2])});
            }
            if (!t.colors.empty()) {
                t.color_texture = t.colors[0].texture;
                t.color_format = t.colors[0].format;
            }
        }
        read_at(address + kOffTargetMultipleDepthTexture, t.depth_texture);
        if (read_at(address + kOffTargetMultipleDepthFormat, v)) t.depth_format = static_cast<TargetFormat>(v);
    } else {
        read_at(address + kOffTargetColorTexture, t.color_texture);
        if (read_at(address + kOffTargetColorFormat, v)) t.color_format = static_cast<TargetFormat>(v);
        read_at(address + kOffTargetDepthTexture, t.depth_texture);
        if (read_at(address + kOffTargetDepthFormat, v)) t.depth_format = static_cast<TargetFormat>(v);
        t.attachments = t.color_format == TargetFormat::none ? 0 : 1;
        if (t.attachments) t.colors.push_back({t.color_texture, 0, t.color_format});
    }
    out = t;
    return true;
}

bool watch_targets() {
    if (g_watching_targets) return true;
    std::string error;
    auto& rt = sw::Runtime::get();
    for (int i = 0; i < 4; ++i) {
        if (rt.hook_rva(kRvaTargetCreateGl[i], &on_target_create, nullptr, error) != sw::HookStatus::ok) return false;
        if (rt.hook_rva(kRvaTargetDeleteGl[i], &on_target_delete, nullptr, error) != sw::HookStatus::ok) return false;
    }
    g_watching_targets = true;
    return true;
}

std::vector<TargetInfo> targets() {
    std::vector<std::uintptr_t> copy;
    {
        std::lock_guard<std::mutex> lock(g_target_mutex);
        copy = g_targets;
    }
    std::vector<TargetInfo> out;
    for (std::uintptr_t a : copy) {
        TargetInfo t;
        if (read_target(a, t)) out.push_back(t);
    }
    return out;
}

bool watch_renderer() {
    if (g_watching_renderer) return true;
    std::string error;
    if (sw::Runtime::get().hook_rva(kRvaFrameRender, &on_frame_function, nullptr, error) != sw::HookStatus::ok) return false;
    g_watching_renderer = true;
    return true;
}

void* renderer() { return reinterpret_cast<void*>(g_renderer.load()); }

const TargetInfo& Pipeline::slot(PipelineSlot s) const {
    static const TargetInfo none;
    const auto i = static_cast<std::size_t>(s);
    return i < slots.size() ? slots[i] : none;
}

bool pipeline(int view, Pipeline& out) {
    const std::uintptr_t r = g_renderer.load();
    if (!r || (view != 0 && view != 1)) return false;
    const std::uintptr_t p = r + (view == 0 ? kOffRendererPipelineMain : kOffRendererPipelineSecond);
    Pipeline pl;
    pl.address = p;
    std::int32_t aa = 0;
    std::uint8_t mb = 0;
    if (!read_at(p + kOffPipelineAaMode, aa) || !read_at(p + kOffPipelineMotionBlur, mb)) return false;
    pl.aa_mode = static_cast<AaMode>(aa);
    pl.motion_blur = mb != 0;
    pl.slots.assign(0x18, TargetInfo{});
    int found = 0;
    for (std::size_t i = 0; i < pl.slots.size(); ++i) {
        std::uintptr_t t = 0;
        if (read_at(p + i * 8, t) && t && read_target(t, pl.slots[i])) ++found;
    }
    if (found < 4) return false;
    out = std::move(pl);
    return true;
}

bool upscaler_inputs(UpscalerInputs& out) {
    Pipeline p;
    if (!pipeline(0, p)) return false;
    const TargetInfo& g = p.slot(PipelineSlot::gbuffer);
    const TargetInfo& scene = p.slot(PipelineSlot::scene);
    const TargetInfo& hist = p.slot(PipelineSlot::history);
    const TargetInfo& aa = p.slot(PipelineSlot::aa_output);
    if (!g.address || g.kind != TargetKind::multiple || g.colors.size() < 3 || !scene.address || !aa.address) return false;
    UpscalerInputs u;
    u.color_texture = scene.color_texture;
    u.velocity_texture = g.colors[2].texture;
    u.velocity_is_rg16f = g.colors[2].format == TargetFormat::rg16f;
    u.depth_texture = g.depth_texture;
    u.history_texture = hist.color_texture;
    u.output_texture = aa.color_texture;
    u.output_fbo = aa.fbo;
    u.input_width = scene.width;
    u.input_height = scene.height;
    u.output_width = aa.width;
    u.output_height = aa.height;
    u.aa_mode = p.aa_mode;
    out = u;
    return true;
}

bool watch_view() {
    if (g_watching_view) return true;
    std::string error;
    if (sw::Runtime::get().hook_rva(kRvaUpdateViewportSize, &on_view_update, nullptr, error) != sw::HookStatus::ok) return false;
    g_watching_view = true;
    return true;
}

bool framebuffer_size(int& width, int& height) {
    const std::uintptr_t g = g_graphics.load();
    std::int32_t w = 0, h = 0;
    if (!g || !read_at(g + kOffGraphicsFramebufferWidth, w) || !read_at(g + kOffGraphicsFramebufferHeight, h) || w <= 0 || h <= 0) return false;
    width = w;
    height = h;
    return true;
}

bool window_size(int& width, int& height) {
    const std::uintptr_t g = g_graphics.load();
    std::int32_t w = 0, h = 0;
    if (!g || !read_at(g + kOffGraphicsWindowWidth, w) || !read_at(g + kOffGraphicsWindowHeight, h) || w <= 0 || h <= 0) return false;
    width = w;
    height = h;
    return true;
}

float aspect() {
    const std::uintptr_t g = g_graphics.load();
    float a = 0;
    return g && read_at(g + kOffGraphicsAspect, a) ? a : 0.0f;
}

bool watch() {
    if (g_watching) return true;
    std::string error;
    if (sw::Runtime::get().hook_rva(kRvaGlfwSwapBuffers, &on_swap, nullptr, error) != sw::HookStatus::ok) return false;
    g_watching = true;
    return true;
}

bool ready() { return g_frames.load() != 0 && static_cast<long long>(GetTickCount64()) - g_last_tick.load() < 1000; }

void* window_dc() {
    const std::uintptr_t w = g_window.load();
    void* dc = nullptr;
    if (!w || !sw::Runtime::get().readable(reinterpret_cast<const void*>(w + kOffWindowDc), sizeof(dc))) return nullptr;
    std::memcpy(&dc, reinterpret_cast<const void*>(w + kOffWindowDc), sizeof(dc));
    return dc;
}

void* (*g_test_resolver)(const char*) = nullptr;   // testing::use_gl_resolver

void* gl_function(const char* name) {
    if (g_test_resolver) return name ? g_test_resolver(name) : nullptr;
    const GlEntry* e = find_entry(name);
    auto& rt = sw::Runtime::get();
    if (!e || !rt.attached()) return nullptr;
    void* fn = nullptr;
    if (!rt.read_rva(e->slot_rva, fn)) return nullptr;
    return fn;
}

bool viewport(int& x, int& y, int& width, int& height) {
    using GetIntegerv = void (*)(unsigned, int*);
    auto fn = reinterpret_cast<GetIntegerv>(gl_function("glGetIntegerv"));
    if (!fn || !g_watching) return false;
    int v[4] = {};
    fn(0x0BA2 /* GL_VIEWPORT */, v);
    x = v[0];
    y = v[1];
    width = v[2];
    height = v[3];
    return width > 0 && height > 0;
}

namespace {
// calls fn(program, location) for every program that declares the uniform; the bound program is restored
template <class F>
int for_each_uniform(const char* name, F&& fn) {
    using GetIntegerv = void (*)(unsigned, int*);
    using IsProgram = unsigned char (*)(unsigned);
    using GetLoc = int (*)(unsigned, const char*);
    using UseProgram = void (*)(unsigned);
    auto get_integerv = reinterpret_cast<GetIntegerv>(gl_function("glGetIntegerv"));
    auto is_program = reinterpret_cast<IsProgram>(gl_function("glIsProgram"));
    auto get_loc = reinterpret_cast<GetLoc>(gl_function("glGetUniformLocation"));
    auto use_program = reinterpret_cast<UseProgram>(gl_function("glUseProgram"));
    if (!g_watching || !name || !get_integerv || !is_program || !get_loc || !use_program) return 0;
    int previous = 0;
    get_integerv(0x8B8D /* GL_CURRENT_PROGRAM */, &previous);
    int taken = 0;
    for (unsigned program = 1; program <= 512; ++program) {
        if (!is_program(program)) continue;
        const int location = get_loc(program, name);
        if (location < 0) continue;
        use_program(program);
        fn(location);
        ++taken;
    }
    use_program(static_cast<unsigned>(previous));
    return taken;
}
}  // namespace

int set_uniform(const char* name, const float* values, int count) {
    if (!values || count < 1 || count > 4) return 0;
    using U1 = void (*)(int, float);
    using U2 = void (*)(int, float, float);
    using U3 = void (*)(int, float, float, float);
    using U4 = void (*)(int, float, float, float, float);
    void* fn = gl_function(count == 1 ? "glUniform1f" : count == 2 ? "glUniform2f" : count == 3 ? "glUniform3f" : "glUniform4f");
    if (!fn) return 0;
    return for_each_uniform(name, [&](int location) {
        switch (count) {
            case 1: reinterpret_cast<U1>(fn)(location, values[0]); break;
            case 2: reinterpret_cast<U2>(fn)(location, values[0], values[1]); break;
            case 3: reinterpret_cast<U3>(fn)(location, values[0], values[1], values[2]); break;
            default: reinterpret_cast<U4>(fn)(location, values[0], values[1], values[2], values[3]); break;
        }
    });
}

int set_uniform_int(const char* name, int value) {
    using U = void (*)(int, int);
    void* fn = gl_function("glUniform1i");
    if (!fn) return 0;
    return for_each_uniform(name, [&](int location) { reinterpret_cast<U>(fn)(location, value); });
}

// ---- texture uniforms (REPORT 3.193) ---------------------------------------------------------------------------------------
namespace {

struct TexEntry {
    std::string name;
    std::vector<std::uint8_t> rgba;   // waiting for the upload (emptied after it)
    int width = 0, height = 0;
    TextureOptions options;
    unsigned texture = 0;             // GL name, 0 = not uploaded
    int unit = -1;
    bool upload = false;              // new pixels to upload
    bool remove = false;
    std::uint64_t sampler_frame = 0;  // frame of the last sampler update
};
std::mutex g_tex_mutex;
std::vector<TexEntry> g_tex;
bool g_tex_registered = false;
std::uint64_t g_tex_frame = 0;
constexpr int kMaxTextureUniforms = 16;
constexpr std::uint64_t kSamplerEvery = 120;

struct Gl {
    void (*get_integerv)(unsigned, int*);
    void (*gen_textures)(int, unsigned*);
    void (*delete_textures)(int, const unsigned*);
    void (*bind_texture)(unsigned, unsigned);
    void (*active_texture)(unsigned);
    void (*tex_parameteri)(unsigned, unsigned, int);
    void (*tex_image_2d)(unsigned, int, int, int, int, int, unsigned, unsigned, const void*);
    void (*generate_mipmap)(unsigned);
    void (*pixel_storei)(unsigned, int);
    void (*bind_buffer)(unsigned, unsigned);
    void (*uniform1i)(int, int);
    bool load() {
        get_integerv = reinterpret_cast<decltype(get_integerv)>(gl_function("glGetIntegerv"));
        gen_textures = reinterpret_cast<decltype(gen_textures)>(gl_function("glGenTextures"));
        delete_textures = reinterpret_cast<decltype(delete_textures)>(gl_function("glDeleteTextures"));
        bind_texture = reinterpret_cast<decltype(bind_texture)>(gl_function("glBindTexture"));
        active_texture = reinterpret_cast<decltype(active_texture)>(gl_function("glActiveTexture"));
        tex_parameteri = reinterpret_cast<decltype(tex_parameteri)>(gl_function("glTexParameteri"));
        tex_image_2d = reinterpret_cast<decltype(tex_image_2d)>(gl_function("glTexImage2D"));
        generate_mipmap = reinterpret_cast<decltype(generate_mipmap)>(gl_function("glGenerateMipmap"));
        pixel_storei = reinterpret_cast<decltype(pixel_storei)>(gl_function("glPixelStorei"));
        bind_buffer = reinterpret_cast<decltype(bind_buffer)>(gl_function("glBindBuffer"));
        uniform1i = reinterpret_cast<decltype(uniform1i)>(gl_function("glUniform1i"));
        return get_integerv && gen_textures && delete_textures && bind_texture && active_texture && tex_parameteri && tex_image_2d &&
               generate_mipmap && pixel_storei && bind_buffer && uniform1i;
    }
};

constexpr unsigned kTexture2D = 0x0DE1, kActiveTexture = 0x84E0, kTexture0 = 0x84C0, kMaxCombinedUnits = 0x8B4D,
                   kUnpackBuffer = 0x88EC, kUnpackBufferBinding = 0x88EF, kUnpackAlignment = 0x0CF5, kUnpackRowLength = 0x0CF2,
                   kTextureBinding2D = 0x8069;

int free_unit(int max_units) {   // from the top; the caller holds g_tex_mutex
    for (int unit = max_units - 1; unit >= max_units - kMaxTextureUniforms; --unit) {
        bool used = false;
        for (const TexEntry& e : g_tex) used = used || e.unit == unit;
        if (!used) return unit;
    }
    return -1;
}

void upload(Gl& gl, TexEntry& e) {
    if (!e.texture) gl.gen_textures(1, &e.texture);
    gl.active_texture(kTexture0 + static_cast<unsigned>(e.unit));
    gl.bind_texture(kTexture2D, e.texture);
    const int wrap = e.options.repeat ? 0x2901 /* GL_REPEAT */ : 0x812F /* GL_CLAMP_TO_EDGE */;
    const bool mips = e.options.mipmaps && e.options.linear;
    gl.tex_parameteri(kTexture2D, 0x2802 /* WRAP_S */, wrap);
    gl.tex_parameteri(kTexture2D, 0x2803 /* WRAP_T */, wrap);
    gl.tex_parameteri(kTexture2D, 0x2801 /* MIN_FILTER */, e.options.linear ? (mips ? 0x2703 : 0x2601) : 0x2600);
    gl.tex_parameteri(kTexture2D, 0x2800 /* MAG_FILTER */, e.options.linear ? 0x2601 : 0x2600);
    const int internal = e.options.srgb ? 0x8C43 /* GL_SRGB8_ALPHA8 */ : 0x8058 /* GL_RGBA8 */;
    gl.tex_image_2d(kTexture2D, 0, internal, e.width, e.height, 0, 0x1908 /* GL_RGBA */, 0x1401 /* GL_UNSIGNED_BYTE */, e.rgba.data());
    if (mips) gl.generate_mipmap(kTexture2D);
    e.rgba.clear();
    e.rgba.shrink_to_fit();
    e.upload = false;
    e.sampler_frame = 0;   // set the sampler now
}

}  // namespace

namespace {
struct KeptUniform {
    std::string name;
    float values[4] = {};
    int count = 0;          // 1..4 floats, or 0 with is_int
    bool is_int = false;
    int int_value = 0;
    std::uint64_t frame = 0;   // last written (0 = at the next frame end)
};
std::vector<KeptUniform> g_kept;   // under g_tex_mutex
}  // namespace

void textures_frame_end() {
    std::lock_guard<std::mutex> lock(g_tex_mutex);
    if (g_kept.empty() && g_tex.empty()) return;
    const std::uint64_t now = ++g_tex_frame;   // counted once a frame
    for (KeptUniform& k : g_kept) {
        if (k.frame != 0 && now - k.frame < kSamplerEvery) continue;
        if (k.is_int) set_uniform_int(k.name.c_str(), k.int_value);
        else set_uniform(k.name.c_str(), k.values, k.count);
        k.frame = now;
    }
    if (g_tex.empty()) return;
    Gl gl{};
    if (!gl.load()) return;
    int active = 0, unpack_buffer = 0, alignment = 4, row_length = 0, max_units = 0;
    gl.get_integerv(kActiveTexture, &active);
    gl.get_integerv(kUnpackBufferBinding, &unpack_buffer);
    gl.get_integerv(kUnpackAlignment, &alignment);
    gl.get_integerv(kUnpackRowLength, &row_length);
    gl.get_integerv(kMaxCombinedUnits, &max_units);
    if (max_units < 32) max_units = 32;
    if (unpack_buffer) gl.bind_buffer(kUnpackBuffer, 0);   // the pixels come from memory, not from a buffer
    gl.pixel_storei(kUnpackAlignment, 4);
    gl.pixel_storei(kUnpackRowLength, 0);

    for (auto it = g_tex.begin(); it != g_tex.end();) {
        TexEntry& e = *it;
        if (e.remove) {
            if (e.texture) {
                if (e.unit >= 0) {
                    gl.active_texture(kTexture0 + static_cast<unsigned>(e.unit));
                    gl.bind_texture(kTexture2D, 0);
                }
                gl.delete_textures(1, &e.texture);
            }
            it = g_tex.erase(it);
            continue;
        }
        if (e.unit < 0) e.unit = free_unit(max_units);
        if (e.unit < 0) {
            ++it;
            continue;
        }
        if (e.upload) upload(gl, e);
        if (e.texture) {   // bound again every frame on its own unit
            gl.active_texture(kTexture0 + static_cast<unsigned>(e.unit));
            gl.bind_texture(kTexture2D, e.texture);
            if (e.sampler_frame == 0 || g_tex_frame - e.sampler_frame >= kSamplerEvery) {
                const int unit = e.unit;
                for_each_uniform(e.name.c_str(), [&](int location) { gl.uniform1i(location, unit); });
                e.sampler_frame = g_tex_frame;
            }
        }
        ++it;
    }

    gl.pixel_storei(kUnpackAlignment, alignment);
    gl.pixel_storei(kUnpackRowLength, row_length);
    if (unpack_buffer) gl.bind_buffer(kUnpackBuffer, static_cast<unsigned>(unpack_buffer));
    gl.active_texture(static_cast<unsigned>(active));
}

namespace {
bool add_texture(const char* name, std::vector<std::uint8_t> rgba, int width, int height, const TextureOptions& options) {
    if (!name || !*name || width <= 0 || height <= 0 || width > 16384 || height > 16384 ||
        rgba.size() != static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 4u)
        return false;
    if (!g_test_resolver && !watch()) return false;
    std::lock_guard<std::mutex> lock(g_tex_mutex);
    for (TexEntry& e : g_tex) {
        if (e.name == name && !e.remove) {   // a new picture for the same sampler: same texture, same unit
            e.rgba = std::move(rgba);
            e.width = width;
            e.height = height;
            e.options = options;
            e.upload = true;
            return true;
        }
    }
    int live = 0;
    for (const TexEntry& e : g_tex) live += e.remove ? 0 : 1;
    if (live >= kMaxTextureUniforms) return false;
    TexEntry e;
    e.name = name;
    e.rgba = std::move(rgba);
    e.width = width;
    e.height = height;
    e.options = options;
    e.upload = true;
    g_tex.push_back(std::move(e));
    return true;
}
}  // namespace

bool texture_uniform(const char* name, const std::wstring& path, const TextureOptions& options, std::string* error) {
    std::vector<std::uint8_t> rgba;
    int width = 0, height = 0;
    std::string why;
    if (!load_image(path, rgba, width, height, why)) {
        if (error) *error = why;
        return false;
    }
    if (!add_texture(name, std::move(rgba), width, height, options)) {
        if (error) *error = "not watching the renderer, or 16 texture uniforms already";
        return false;
    }
    return true;
}

bool texture_uniform_rgba(const char* name, const std::uint8_t* rgba, int width, int height, const TextureOptions& options) {
    if (!rgba || width <= 0 || height <= 0) return false;
    return add_texture(name, std::vector<std::uint8_t>(rgba, rgba + static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 4u),
                       width, height, options);
}

namespace {
bool keep(const char* name, const float* values, int count, bool is_int, int int_value) {
    if (!name || !*name) return false;
    if (!g_test_resolver && !watch()) return false;
    std::lock_guard<std::mutex> lock(g_tex_mutex);
    for (auto it = g_kept.begin(); it != g_kept.end(); ++it) {
        if (it->name != name) continue;
        if (!is_int && count == 0) {
            g_kept.erase(it);
            return true;
        }
        it->is_int = is_int;
        it->int_value = int_value;
        it->count = count;
        for (int i = 0; i < count; ++i) it->values[i] = values[i];
        it->frame = 0;   // written at the next frame end
        return true;
    }
    if (!is_int && count == 0) return true;
    KeptUniform k;
    k.name = name;
    k.is_int = is_int;
    k.int_value = int_value;
    k.count = count;
    for (int i = 0; i < count; ++i) k.values[i] = values[i];
    g_kept.push_back(k);
    return true;
}
}  // namespace

bool keep_uniform(const char* name, const float* values, int count) {
    if (count < 0 || count > 4 || (count > 0 && !values)) return false;
    return keep(name, values, count, false, 0);
}

bool keep_uniform_int(const char* name, int value) { return keep(name, nullptr, 0, true, value); }

void remove_texture_uniform(const char* name) {
    if (!name) return;
    std::lock_guard<std::mutex> lock(g_tex_mutex);
    for (TexEntry& e : g_tex)
        if (e.name == name) e.remove = true;
}

int texture_unit(const char* name) {
    if (!name) return -1;
    std::lock_guard<std::mutex> lock(g_tex_mutex);
    for (const TexEntry& e : g_tex)
        if (e.name == name && !e.remove && e.texture) return e.unit;
    return -1;
}

namespace testing {
void use_gl_resolver(void* (*resolver)(const char* name)) {
    g_test_resolver = resolver;
    g_watching = resolver != nullptr;   // for_each_uniform needs it; there is no game to hook
}
void run_frame_end() { textures_frame_end(); }
}  // namespace testing

#else

int set_uniform(const char*, const float*, int) { return 0; }
int set_uniform_int(const char*, int) { return 0; }
bool texture_uniform(const char*, const std::wstring&, const TextureOptions&, std::string*) { return false; }
bool texture_uniform_rgba(const char*, const std::uint8_t*, int, int, const TextureOptions&) { return false; }
void remove_texture_uniform(const char*) {}
int texture_unit(const char*) { return -1; }
bool keep_uniform(const char*, const float*, int) { return false; }
bool keep_uniform_int(const char*, int) { return false; }
namespace testing {
void use_gl_resolver(void* (*)(const char*)) {}
void run_frame_end() {}
}  // namespace testing

bool watch() { return false; }
bool read_target(std::uintptr_t, TargetInfo&) { return false; }
bool watch_targets() { return false; }
std::vector<TargetInfo> targets() { return {}; }
bool watch_view() { return false; }
bool watch_renderer() { return false; }
void* renderer() { return nullptr; }
const TargetInfo& Pipeline::slot(PipelineSlot) const {
    static const TargetInfo none;
    return none;
}
bool pipeline(int, Pipeline&) { return false; }
bool upscaler_inputs(UpscalerInputs&) { return false; }
bool framebuffer_size(int&, int&) { return false; }
bool window_size(int&, int&) { return false; }
float aspect() { return 0.0f; }
bool ready() { return false; }
void* window_dc() { return nullptr; }
void* gl_function(const char*) { return nullptr; }
bool viewport(int&, int&, int&, int&) { return false; }

#endif

bool on_frame_end(FrameCallback callback, void* user) {
    if (!g_watching || !callback) return false;
    std::lock_guard<std::mutex> lock(g_mutex);
    for (const Cb& c : g_callbacks)
        if (c.fn == callback && c.user == user) return false;
    g_callbacks.push_back({callback, user});
    return true;
}

void remove_callbacks() {
    std::lock_guard<std::mutex> lock(g_mutex);
    g_callbacks.clear();
}

std::uint64_t frames() { return g_frames.load(); }
double frame_ms() { return g_frame_ms.load(); }
void* window() { return reinterpret_cast<void*>(g_window.load()); }

const GlEntry* gl_entry(const char* name) { return find_entry(name); }

int gl_uses(const char* name) {
    const GlEntry* e = find_entry(name);
    return e ? e->uses : 0;
}

unsigned gl_internal_format(TargetFormat f) {
    switch (f) {
        case TargetFormat::depth24:
        case TargetFormat::depth24_shadow: return 0x81A6;
        case TargetFormat::depth24_stencil8: return 0x88F0;
        case TargetFormat::rgba8: return 0x8058;
        case TargetFormat::rgba16f: return 0x881A;
        case TargetFormat::rgba32f: return 0x8814;
        case TargetFormat::r8: return 0x8229;
        case TargetFormat::r16f: return 0x822D;
        case TargetFormat::rg8: return 0x822B;
        case TargetFormat::rg16f: return 0x822F;
        default: return 0;
    }
}

int bytes_per_pixel(TargetFormat f) {
    switch (f) {
        case TargetFormat::rgba8:
        case TargetFormat::rg16f: return 4;
        case TargetFormat::rgba16f: return 8;
        case TargetFormat::rgba32f: return 16;
        case TargetFormat::r8: return 1;
        case TargetFormat::r16f:
        case TargetFormat::rg8: return 2;
        default: return 0;
    }
}

std::uint32_t renderer_shader_offset(const char* shader) {
    if (!shader) return 0;
    const std::size_t n = std::strlen(shader);
    for (std::size_t i = 0; i < kRendererShaderCount; ++i) {
        const char* list = kRendererShaders[i].shaders;
        for (const char* p = list; *p;) {
            const char* e = std::strchr(p, ',');
            const std::size_t len = e ? static_cast<std::size_t>(e - p) : std::strlen(p);
            if (len == n && std::strncmp(p, shader, n) == 0) return kRendererShaders[i].offset;
            if (!e) break;
            p = e + 1;
        }
    }
    return 0;
}

// ---- the game's shader programs (REPORT 3.312) --------------------------------------------------------------------------------------

namespace {

void* default_gl_resolver(const char* name) {
    static HMODULE gl = GetModuleHandleW(L"opengl32.dll");
    if (!gl) return nullptr;
    using WglGet = PROC(WINAPI*)(LPCSTR);
    static const auto wgl_get = reinterpret_cast<WglGet>(GetProcAddress(gl, "wglGetProcAddress"));
    void* p = wgl_get ? reinterpret_cast<void*>(wgl_get(name)) : nullptr;
    const auto v = reinterpret_cast<std::intptr_t>(p);
    if (v == 0 || v == 1 || v == 2 || v == 3 || v == -1) p = reinterpret_cast<void*>(GetProcAddress(gl, name));
    return p;
}

struct ProgramGl {
    unsigned char(__stdcall* IsProgram)(unsigned) = nullptr;
    int(__stdcall* GetUniformLocation)(unsigned, const char*) = nullptr;
    void(__stdcall* GetProgramiv)(unsigned, unsigned, int*) = nullptr;
    void(__stdcall* GetActiveUniform)(unsigned, unsigned, int, int*, int*, unsigned*, char*) = nullptr;
    void(__stdcall* GetUniformfv)(unsigned, int, float*) = nullptr;
    void(__stdcall* GetUniformiv)(unsigned, int, int*) = nullptr;
    void(__stdcall* Uniform1i)(int, int) = nullptr;
    void(__stdcall* Uniform1fv)(int, int, const float*) = nullptr;
    void(__stdcall* Uniform2fv)(int, int, const float*) = nullptr;
    void(__stdcall* Uniform3fv)(int, int, const float*) = nullptr;
    void(__stdcall* Uniform4fv)(int, int, const float*) = nullptr;
    void(__stdcall* UniformMatrix3fv)(int, int, unsigned char, const float*) = nullptr;
    void(__stdcall* UniformMatrix4fv)(int, int, unsigned char, const float*) = nullptr;
    // building and drawing (REPORT 3.313)
    unsigned(__stdcall* CreateShader)(unsigned) = nullptr;
    void(__stdcall* ShaderSource)(unsigned, int, const char* const*, const int*) = nullptr;
    void(__stdcall* CompileShader)(unsigned) = nullptr;
    void(__stdcall* GetShaderiv)(unsigned, unsigned, int*) = nullptr;
    void(__stdcall* GetShaderInfoLog)(unsigned, int, int*, char*) = nullptr;
    unsigned(__stdcall* CreateProgram)() = nullptr;
    void(__stdcall* AttachShader)(unsigned, unsigned) = nullptr;
    void(__stdcall* LinkProgram)(unsigned) = nullptr;
    void(__stdcall* GetProgramInfoLog)(unsigned, int, int*, char*) = nullptr;
    void(__stdcall* DeleteShader)(unsigned) = nullptr;
    void(__stdcall* DeleteProgram)(unsigned) = nullptr;
    void(__stdcall* UseProgram)(unsigned) = nullptr;
    void(__stdcall* GenVertexArrays)(int, unsigned*) = nullptr;
    void(__stdcall* BindVertexArray)(unsigned) = nullptr;
    void(__stdcall* ActiveTexture)(unsigned) = nullptr;
    void(__stdcall* BindSampler)(unsigned, unsigned) = nullptr;
    void(__stdcall* BindFramebuffer)(unsigned, unsigned) = nullptr;
    void(__stdcall* BindBuffer)(unsigned, unsigned) = nullptr;
};

template <typename T>
bool load_one(GlResolver r, T& fn, const char* name) {
    fn = reinterpret_cast<T>(r(name));
    return fn != nullptr;
}

// The functions for this resolver (render thread; the last resolver's table is kept).
const ProgramGl* program_gl(GlResolver resolver) {
    static ProgramGl table;
    static GlResolver loaded_for = nullptr;
    static bool ok = false;
    if (!resolver) resolver = &default_gl_resolver;
    if (loaded_for != resolver) {
        loaded_for = resolver;
        ok = load_one(resolver, table.IsProgram, "glIsProgram") && load_one(resolver, table.GetUniformLocation, "glGetUniformLocation") &&
             load_one(resolver, table.GetProgramiv, "glGetProgramiv") && load_one(resolver, table.GetActiveUniform, "glGetActiveUniform") &&
             load_one(resolver, table.GetUniformfv, "glGetUniformfv") && load_one(resolver, table.GetUniformiv, "glGetUniformiv") &&
             load_one(resolver, table.Uniform1i, "glUniform1i") && load_one(resolver, table.Uniform1fv, "glUniform1fv") &&
             load_one(resolver, table.Uniform2fv, "glUniform2fv") && load_one(resolver, table.Uniform3fv, "glUniform3fv") &&
             load_one(resolver, table.Uniform4fv, "glUniform4fv") && load_one(resolver, table.UniformMatrix3fv, "glUniformMatrix3fv") &&
             load_one(resolver, table.UniformMatrix4fv, "glUniformMatrix4fv") && load_one(resolver, table.CreateShader, "glCreateShader") &&
             load_one(resolver, table.ShaderSource, "glShaderSource") && load_one(resolver, table.CompileShader, "glCompileShader") &&
             load_one(resolver, table.GetShaderiv, "glGetShaderiv") && load_one(resolver, table.GetShaderInfoLog, "glGetShaderInfoLog") &&
             load_one(resolver, table.CreateProgram, "glCreateProgram") && load_one(resolver, table.AttachShader, "glAttachShader") &&
             load_one(resolver, table.LinkProgram, "glLinkProgram") && load_one(resolver, table.GetProgramInfoLog, "glGetProgramInfoLog") &&
             load_one(resolver, table.DeleteShader, "glDeleteShader") && load_one(resolver, table.DeleteProgram, "glDeleteProgram") &&
             load_one(resolver, table.UseProgram, "glUseProgram") && load_one(resolver, table.GenVertexArrays, "glGenVertexArrays") &&
             load_one(resolver, table.BindVertexArray, "glBindVertexArray") && load_one(resolver, table.ActiveTexture, "glActiveTexture") &&
             load_one(resolver, table.BindSampler, "glBindSampler") && load_one(resolver, table.BindFramebuffer, "glBindFramebuffer") &&
             load_one(resolver, table.BindBuffer, "glBindBuffer");
    }
    return ok ? &table : nullptr;
}

constexpr unsigned kGlFloat = 0x1406, kGlVec2 = 0x8B50, kGlVec3 = 0x8B51, kGlVec4 = 0x8B52, kGlInt = 0x1404, kGlBool = 0x8B56, kGlMat3 = 0x8B5B,
                   kGlMat4 = 0x8B5C, kGlActiveUniforms = 0x8B86;

// The type of the uniform `name` (an array element "a[3]" has the type of "a") in program p; 0 when it has none.
unsigned uniform_type(const ProgramGl& g, unsigned p, const std::string& name) {
    const std::string base = name.substr(0, name.find('['));
    int count = 0;
    g.GetProgramiv(p, kGlActiveUniforms, &count);
    for (int i = 0; i < count; ++i) {
        char n[256] = {};
        int size = 0;
        unsigned type = 0;
        g.GetActiveUniform(p, static_cast<unsigned>(i), sizeof(n) - 1, nullptr, &size, &type, n);
        const std::string got(n);
        if (got.substr(0, got.find('[')) == base) return type;
    }
    return 0;
}

}  // namespace

unsigned find_program(const std::vector<std::string>& uniforms, GlResolver resolver) {
    const ProgramGl* g = program_gl(resolver);
    if (!g || uniforms.empty()) return 0;
    for (unsigned id = 1; id <= 4096; ++id) {
        if (!g->IsProgram(id)) continue;
        bool all = true;
        for (const std::string& u : uniforms) all = all && g->GetUniformLocation(id, u.c_str()) >= 0;
        if (all) return id;
    }
    return 0;
}

unsigned light_program(GlResolver resolver) {
    static unsigned cached = 0, calls = 0;
    const ProgramGl* g = program_gl(resolver);
    if (!g) return 0;
    if (cached && g->IsProgram(cached) && g->GetUniformLocation(cached, "gnormal") >= 0) return cached;
    cached = 0;
    if (calls++ % 120 != 0) return 0;   // looked recently: not every frame while there is none (the menu)
    cached = find_program({"gnormal", "sun_light_direction"}, resolver);
    return cached;
}

int copy_uniforms(unsigned from, unsigned to, const std::vector<std::string>& names, GlResolver resolver) {
    const ProgramGl* g = program_gl(resolver);
    if (!g || !from || !to) return 0;
    int copied = 0;
    for (const std::string& n : names) {
        const int src = g->GetUniformLocation(from, n.c_str());
        const int dst = g->GetUniformLocation(to, n.c_str());
        if (src < 0 || dst < 0) continue;
        const unsigned type = uniform_type(*g, to, n);
        float v[16] = {};
        if (type == kGlInt || type == kGlBool) {
            int i = 0;
            g->GetUniformiv(from, src, &i);
            g->Uniform1i(dst, i);
            ++copied;
            continue;
        }
        g->GetUniformfv(from, src, v);
        switch (type) {
            case kGlFloat: g->Uniform1fv(dst, 1, v); break;
            case kGlVec2: g->Uniform2fv(dst, 1, v); break;
            case kGlVec3: g->Uniform3fv(dst, 1, v); break;
            case kGlVec4: g->Uniform4fv(dst, 1, v); break;
            case kGlMat3: g->UniformMatrix3fv(dst, 1, 0, v); break;
            case kGlMat4: g->UniformMatrix4fv(dst, 1, 0, v); break;
            default: continue;
        }
        ++copied;
    }
    return copied;
}

std::vector<std::string> active_uniforms(unsigned program, const std::vector<std::string>& skip_prefixes, GlResolver resolver) {
    std::vector<std::string> out;
    const ProgramGl* g = program_gl(resolver);
    if (!g || !program) return out;
    int count = 0;
    g->GetProgramiv(program, kGlActiveUniforms, &count);
    for (int i = 0; i < count; ++i) {
        char name[256] = {};
        int size = 0;
        unsigned type = 0;
        g->GetActiveUniform(program, static_cast<unsigned>(i), sizeof(name) - 1, nullptr, &size, &type, name);
        const std::string n = name;
        bool skip = false;
        for (const std::string& pre : skip_prefixes) skip = skip || n.rfind(pre, 0) == 0;
        if (skip) continue;
        if (!(type == kGlFloat || type == kGlVec2 || type == kGlVec3 || type == kGlVec4 || type == kGlInt || type == kGlBool ||
              type == kGlMat3 || type == kGlMat4))
            continue;   // samplers and the rest
        const std::size_t br = n.find('[');
        if (br == std::string::npos) {
            out.push_back(n);
            continue;
        }
        for (int k = 0; k < size; ++k) out.push_back(n.substr(0, br) + "[" + std::to_string(k) + "]");
    }
    return out;
}

// ---- drawing your own shaders (REPORT 3.313) ---------------------------------------------------------------------------------------

namespace {

constexpr unsigned kGlFragmentShader = 0x8B30, kGlVertexShader = 0x8B31, kGlCompileStatus = 0x8B81, kGlLinkStatus = 0x8B82,
                   kGlInfoLogLength = 0x8B84, kGlTexture0 = 0x84C0, kGlReadFramebuffer = 0x8CA8, kGlDrawFramebuffer = 0x8CA9,
                   kGlCurrentProgram = 0x8B8D, kGlVertexArrayBinding = 0x85B5, kGlActiveTexture = 0x84E0,
                   kGlDrawFramebufferBinding = 0x8CA6, kGlReadFramebufferBinding = 0x8CAA, kGlSamplerBinding = 0x8919,
                   kGlFramebufferSrgb = 0x8DB9, kGlPixelUnpackBuffer = 0x88EC, kGlPixelUnpackBufferBinding = 0x88EF;
constexpr int kMaxUnits = 16;

const char kFullscreenVertex[] = R"(#version 330
out vec2 v_uv;
void main() {
    vec2 p = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2));
    v_uv = p;
    gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
}
)";

std::string info_log(const ProgramGl& g, unsigned object, bool program) {
    int n = 0;
    if (program) g.GetProgramiv(object, kGlInfoLogLength, &n);
    else g.GetShaderiv(object, kGlInfoLogLength, &n);
    if (n <= 1) return "(no message)";
    std::string s(static_cast<std::size_t>(n), '\0');
    if (program) g.GetProgramInfoLog(object, n, nullptr, s.data());
    else g.GetShaderInfoLog(object, n, nullptr, s.data());
    while (!s.empty() && (s.back() == '\0' || s.back() == '\n' || s.back() == '\r')) s.pop_back();
    return s;
}

unsigned compile_stage(const ProgramGl& g, unsigned kind, const std::string& source, std::string& error) {
    const unsigned sh = g.CreateShader(kind);
    const char* text = source.c_str();
    g.ShaderSource(sh, 1, &text, nullptr);
    g.CompileShader(sh);
    int ok = 0;
    g.GetShaderiv(sh, kGlCompileStatus, &ok);
    if (ok) return sh;
    error = info_log(g, sh, false);
    g.DeleteShader(sh);
    return 0;
}

void set_enabled(unsigned cap, unsigned char on) {
    if (on) glEnable(cap);
    else glDisable(cap);
}

}  // namespace

const char* fullscreen_vertex_glsl() { return kFullscreenVertex; }

unsigned build_program(const std::string& vertex_glsl, const std::string& fragment_glsl, std::string* error, GlResolver resolver) {
    const ProgramGl* g = program_gl(resolver);
    std::string why;
    unsigned program = 0;
    if (!g || !wglGetCurrentContext()) {
        why = "no GL 3.3 context on this thread";
    } else if (const unsigned vs = compile_stage(*g, kGlVertexShader, vertex_glsl, why); !vs) {
        why = "vertex: " + why;
    } else if (const unsigned fs = compile_stage(*g, kGlFragmentShader, fragment_glsl, why); !fs) {
        g->DeleteShader(vs);
        why = "fragment: " + why;
    } else {
        program = g->CreateProgram();
        g->AttachShader(program, vs);
        g->AttachShader(program, fs);
        g->LinkProgram(program);
        g->DeleteShader(vs);   // the program keeps them while it lives
        g->DeleteShader(fs);
        int ok = 0;
        g->GetProgramiv(program, kGlLinkStatus, &ok);
        if (!ok) {
            why = "link: " + info_log(*g, program, true);
            g->DeleteProgram(program);
            program = 0;
        }
    }
    if (error) *error = program ? std::string() : why;
    return program;
}

void delete_program(unsigned program, GlResolver resolver) {
    if (const ProgramGl* g = program_gl(resolver); g && program && wglGetCurrentContext()) g->DeleteProgram(program);
}

// ints_: 0 program, 1 vao, 2 active unit, 3 read fb, 4 draw fb, 5 read buffer, 6..9 viewport, 10 unpack buffer,
//        16 .. 16 + units textures, 32 .. 32 + units samplers. flags_: 0 blend, 1 depth, 2 cull, 3 scissor, 4 stencil, 5 sRGB, 6..9 mask.
GlState::GlState(int texture_units, GlResolver resolver) : resolver_(resolver) {
    const ProgramGl* g = program_gl(resolver);
    if (!g || !wglGetCurrentContext()) return;
    units_ = texture_units < 0 ? 0 : (texture_units > kMaxUnits ? kMaxUnits : texture_units);
    glGetIntegerv(kGlCurrentProgram, &ints_[0]);
    glGetIntegerv(kGlVertexArrayBinding, &ints_[1]);
    glGetIntegerv(kGlActiveTexture, &ints_[2]);
    for (int u = 0; u < units_; ++u) {
        g->ActiveTexture(kGlTexture0 + static_cast<unsigned>(u));
        glGetIntegerv(GL_TEXTURE_BINDING_2D, &ints_[16 + u]);
        glGetIntegerv(kGlSamplerBinding, &ints_[32 + u]);
    }
    glGetIntegerv(kGlReadFramebufferBinding, &ints_[3]);
    glGetIntegerv(kGlDrawFramebufferBinding, &ints_[4]);
    glGetIntegerv(GL_READ_BUFFER, &ints_[5]);
    glGetIntegerv(GL_VIEWPORT, &ints_[6]);
    glGetIntegerv(kGlPixelUnpackBufferBinding, &ints_[10]);
    glGetBooleanv(GL_COLOR_WRITEMASK, &flags_[6]);
    flags_[0] = glIsEnabled(GL_BLEND);
    flags_[1] = glIsEnabled(GL_DEPTH_TEST);
    flags_[2] = glIsEnabled(GL_CULL_FACE);
    flags_[3] = glIsEnabled(GL_SCISSOR_TEST);
    flags_[4] = glIsEnabled(GL_STENCIL_TEST);
    flags_[5] = glIsEnabled(kGlFramebufferSrgb);
    // the plain state of a pass
    glDisable(GL_BLEND);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_STENCIL_TEST);
    glDisable(kGlFramebufferSrgb);   // copy and draw without colour conversion
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    g->BindBuffer(kGlPixelUnpackBuffer, 0);
    g->ActiveTexture(kGlTexture0);
    ok_ = true;
}

GlState::~GlState() {
    if (!ok_) return;
    const ProgramGl* g = program_gl(resolver_);
    if (!g) return;
    g->UseProgram(static_cast<unsigned>(ints_[0]));
    g->BindVertexArray(static_cast<unsigned>(ints_[1]));
    for (int u = 0; u < units_; ++u) {
        g->ActiveTexture(kGlTexture0 + static_cast<unsigned>(u));
        glBindTexture(GL_TEXTURE_2D, static_cast<unsigned>(ints_[16 + u]));
        g->BindSampler(static_cast<unsigned>(u), static_cast<unsigned>(ints_[32 + u]));
    }
    g->ActiveTexture(static_cast<unsigned>(ints_[2]));
    g->BindFramebuffer(kGlReadFramebuffer, static_cast<unsigned>(ints_[3]));
    g->BindFramebuffer(kGlDrawFramebuffer, static_cast<unsigned>(ints_[4]));
    glReadBuffer(static_cast<unsigned>(ints_[5]));
    g->BindBuffer(kGlPixelUnpackBuffer, static_cast<unsigned>(ints_[10]));
    glViewport(ints_[6], ints_[7], ints_[8], ints_[9]);
    glColorMask(flags_[6], flags_[7], flags_[8], flags_[9]);
    set_enabled(GL_BLEND, flags_[0]);
    set_enabled(GL_DEPTH_TEST, flags_[1]);
    set_enabled(GL_CULL_FACE, flags_[2]);
    set_enabled(GL_SCISSOR_TEST, flags_[3]);
    set_enabled(GL_STENCIL_TEST, flags_[4]);
    set_enabled(kGlFramebufferSrgb, flags_[5]);
}

bool draw_fullscreen(GlResolver resolver) {
    const ProgramGl* g = program_gl(resolver);
    const HGLRC context = wglGetCurrentContext();
    if (!g || !context) return false;
    static HGLRC made_for = nullptr;   // render thread; a new context (the window made again) gets a new vertex array
    static unsigned vao = 0;
    if (made_for != context || !vao) {
        vao = 0;
        g->GenVertexArrays(1, &vao);
        made_for = context;
    }
    if (!vao) return false;
    g->BindVertexArray(vao);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    return true;
}

}  // namespace sw::render
