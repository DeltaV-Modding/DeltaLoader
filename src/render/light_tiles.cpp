// light_tiles.cpp - all omni lamps of a pass in one screen pass over tiles (REPORT 3.259). See sw/lights.hpp.
//
// The game draws every omni lamp as its own sphere with light_omni.glslf: every lamp reads the G-buffer (depth, normal, colour, water
// depth) and blends its light into the target - with the camera inside the sphere over the whole screen. Here the per-lamp draw only
// records the lamp; at the end of the pass one triangle over the screen runs a shader that loops over the lamps of its 32 x 32 pixel
// tile. The light of one lamp is the game's own code: light_omni.glslf is read from rom\graphics\shaders at run time (it is not part
// of this repository) and its main() becomes a function that the loop calls once per lamp, with the lamp's four values
// (light_pos_range, light_color, fog_density, is_render_halo) as globals instead of uniforms. A lamp is left out of a pixel only where
// the game's shader gives exactly 0 for it: the surface farther from the lamp than its radius (the same expression as the shader's)
// and, for a lamp with a halo, the view ray farther from the lamp's centre than its radius.

#include "sw/render/lights.hpp"

#include "sw/render/render.hpp"
#include "sw/core/runtime.hpp"

#include <windows.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <regex>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace sw::lights {

namespace {

using GLuint = unsigned;
using GLint = int;
using GLenum = unsigned;
using GLsizei = int;
using GLboolean = unsigned char;
using GLchar = char;
using GLsizeiptr = std::intptr_t;

constexpr GLenum kTextureBuffer = 0x8C2A, kTextureBindingBuffer = 0x8C2C, kRgba32f = 0x8814, kR32ui = 0x8236, kStreamDraw = 0x88E0;
constexpr GLenum kCurrentProgram = 0x8B8D, kVertexArrayBinding = 0x85B5, kActiveTexture = 0x84E0, kTexture0 = 0x84C0;
constexpr GLenum kViewport = 0x0BA2, kCullFace = 0x0B44, kDepthTest = 0x0B71, kBlend = 0x0BE2, kTriangles = 4;
constexpr GLenum kFragmentShader = 0x8B30, kVertexShader = 0x8B31, kCompileStatus = 0x8B81, kLinkStatus = 0x8B82;
constexpr GLenum kInfoLogLength = 0x8B84, kActiveUniforms = 0x8B86;
constexpr GLenum kBlendSrcRgb = 0x80C9, kBlendDstRgb = 0x80C8, kOne = 1;
constexpr GLenum kFloat = 0x1406, kVec2 = 0x8B50, kVec3 = 0x8B51, kVec4 = 0x8B52, kInt = 0x1404, kMat4 = 0x8B5C, kSampler2D = 0x8B5E;
constexpr int kTile = 32;
constexpr int kUnitLamps = 14, kUnitTiles = 15;

struct Gl {
    void(WINAPI* GetIntegerv)(GLenum, GLint*);
    GLboolean(WINAPI* IsEnabled)(GLenum);
    void(WINAPI* Enable)(GLenum);
    void(WINAPI* Disable)(GLenum);
    void(WINAPI* GenTextures)(GLsizei, GLuint*);
    void(WINAPI* BindTexture)(GLenum, GLuint);
    void(WINAPI* DrawArrays)(GLenum, GLint, GLsizei);
    GLuint(WINAPI* CreateShader)(GLenum);
    void(WINAPI* ShaderSource)(GLuint, GLsizei, const GLchar* const*, const GLint*);
    void(WINAPI* CompileShader)(GLuint);
    void(WINAPI* GetShaderiv)(GLuint, GLenum, GLint*);
    void(WINAPI* GetShaderInfoLog)(GLuint, GLsizei, GLsizei*, GLchar*);
    GLuint(WINAPI* CreateProgram)();
    void(WINAPI* AttachShader)(GLuint, GLuint);
    void(WINAPI* LinkProgram)(GLuint);
    void(WINAPI* GetProgramiv)(GLuint, GLenum, GLint*);
    void(WINAPI* GetProgramInfoLog)(GLuint, GLsizei, GLsizei*, GLchar*);
    void(WINAPI* DeleteShader)(GLuint);
    void(WINAPI* UseProgram)(GLuint);
    GLint(WINAPI* GetUniformLocation)(GLuint, const GLchar*);
    void(WINAPI* GetActiveUniform)(GLuint, GLuint, GLsizei, GLsizei*, GLint*, GLenum*, GLchar*);
    void(WINAPI* GetUniformfv)(GLuint, GLint, float*);
    void(WINAPI* GetUniformiv)(GLuint, GLint, GLint*);
    void(WINAPI* Uniform1i)(GLint, GLint);
    void(WINAPI* Uniform1fv)(GLint, GLsizei, const float*);
    void(WINAPI* Uniform2fv)(GLint, GLsizei, const float*);
    void(WINAPI* Uniform3fv)(GLint, GLsizei, const float*);
    void(WINAPI* Uniform4fv)(GLint, GLsizei, const float*);
    void(WINAPI* UniformMatrix4fv)(GLint, GLsizei, GLboolean, const float*);
    void(WINAPI* GenVertexArrays)(GLsizei, GLuint*);
    void(WINAPI* BindVertexArray)(GLuint);
    void(WINAPI* ActiveTexture)(GLenum);
    void(WINAPI* GenBuffers)(GLsizei, GLuint*);
    void(WINAPI* BindBuffer)(GLenum, GLuint);
    void(WINAPI* BufferData)(GLenum, GLsizeiptr, const void*, GLenum);
    void(WINAPI* TexBuffer)(GLenum, GLenum, GLuint);
};

template <typename T>
bool load11(HMODULE m, T& fn, const char* name) {
    fn = reinterpret_cast<T>(GetProcAddress(m, name));
    return fn != nullptr;
}
template <typename T>
bool load(T& fn, const char* name) {
    fn = reinterpret_cast<T>(render::gl_function(name));
    if (!fn) {
        using WglGet = PROC(WINAPI*)(LPCSTR);   // looked up at run time: swbridge does not link opengl32
        static const auto get = reinterpret_cast<WglGet>(GetProcAddress(GetModuleHandleW(L"opengl32.dll"), "wglGetProcAddress"));
        void* p = get ? reinterpret_cast<void*>(get(name)) : nullptr;
        const auto v = reinterpret_cast<std::intptr_t>(p);
        if (v != 0 && v != 1 && v != 2 && v != 3 && v != -1) fn = reinterpret_cast<T>(p);
    }
    return fn != nullptr;
}
bool load_gl(Gl& g) {
    HMODULE m = GetModuleHandleW(L"opengl32.dll");
    return m && load11(m, g.GetIntegerv, "glGetIntegerv") && load11(m, g.IsEnabled, "glIsEnabled") && load11(m, g.Enable, "glEnable") &&
           load11(m, g.Disable, "glDisable") && load11(m, g.GenTextures, "glGenTextures") && load11(m, g.BindTexture, "glBindTexture") &&
           load11(m, g.DrawArrays, "glDrawArrays") && load(g.CreateShader, "glCreateShader") && load(g.ShaderSource, "glShaderSource") &&
           load(g.CompileShader, "glCompileShader") && load(g.GetShaderiv, "glGetShaderiv") &&
           load(g.GetShaderInfoLog, "glGetShaderInfoLog") && load(g.CreateProgram, "glCreateProgram") &&
           load(g.AttachShader, "glAttachShader") && load(g.LinkProgram, "glLinkProgram") && load(g.GetProgramiv, "glGetProgramiv") &&
           load(g.GetProgramInfoLog, "glGetProgramInfoLog") && load(g.DeleteShader, "glDeleteShader") &&
           load(g.UseProgram, "glUseProgram") && load(g.GetUniformLocation, "glGetUniformLocation") &&
           load(g.GetActiveUniform, "glGetActiveUniform") && load(g.GetUniformfv, "glGetUniformfv") &&
           load(g.GetUniformiv, "glGetUniformiv") && load(g.Uniform1i, "glUniform1i") && load(g.Uniform1fv, "glUniform1fv") &&
           load(g.Uniform2fv, "glUniform2fv") && load(g.Uniform3fv, "glUniform3fv") && load(g.Uniform4fv, "glUniform4fv") &&
           load(g.UniformMatrix4fv, "glUniformMatrix4fv") && load(g.GenVertexArrays, "glGenVertexArrays") &&
           load(g.BindVertexArray, "glBindVertexArray") && load(g.ActiveTexture, "glActiveTexture") && load(g.GenBuffers, "glGenBuffers") &&
           load(g.BindBuffer, "glBindBuffer") && load(g.BufferData, "glBufferData") && load(g.TexBuffer, "glTexBuffer");
}

struct Lamp {
    float pos[3];
    float range;
    float color[3];
    float fog;
    float halo;
};

struct State {
    bool loaded = false, broken = false;
    std::string why;               // why the tiles are off (empty: on)
    Gl gl{};
    GLuint program = 0, vao = 0, lamp_buf = 0, tile_buf = 0, lamp_tex = 0, tile_tex = 0;
    GLint u_lamps = -1, u_tiles = -1, u_viewport = -1, u_tiles_x = -1, u_tile = -1;
    bool recording = false;
    std::vector<Lamp> lamps;
    std::vector<std::uint32_t> tiles;
    std::vector<std::vector<std::uint32_t>> lists;
    bool told_blend = false;
};
State g_t;
std::atomic<bool> g_tiled{false};
std::atomic<long long> s_frames{0}, s_lamps{0}, s_entries{0}, s_full{0}, s_passes{0};

std::wstring shader_folder() {
    wchar_t exe[MAX_PATH * 2]{};
    const DWORD n = GetModuleFileNameW(nullptr, exe, static_cast<DWORD>(std::size(exe)));
    std::wstring p(exe, n);
    const std::size_t at = p.find_last_of(L"\\/");
    return (at == std::wstring::npos ? std::wstring() : p.substr(0, at)) + L"\\rom\\graphics\\shaders";
}

bool read_text(const std::wstring& path, std::string& out) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    std::ostringstream s;
    s << f.rdbuf();
    out = s.str();
    return true;
}

std::string info_log(Gl& g, GLuint object, bool program) {
    GLint n = 0;
    if (program) g.GetProgramiv(object, kInfoLogLength, &n);
    else g.GetShaderiv(object, kInfoLogLength, &n);
    if (n <= 1) return "(no message)";
    std::string s(static_cast<std::size_t>(n), '\0');
    if (program) g.GetProgramInfoLog(object, n, nullptr, s.data());
    else g.GetShaderInfoLog(object, n, nullptr, s.data());
    while (!s.empty() && (s.back() == '\0' || s.back() == '\n' || s.back() == '\r')) s.pop_back();
    return s.substr(0, 300);
}

GLuint compile(Gl& g, GLenum kind, const std::string& source, std::string& error) {
    const GLuint s = g.CreateShader(kind);
    const char* p = source.c_str();
    g.ShaderSource(s, 1, &p, nullptr);
    g.CompileShader(s);
    GLint ok = 0;
    g.GetShaderiv(s, kCompileStatus, &ok);
    if (!ok) {
        error = info_log(g, s, false);
        g.DeleteShader(s);
        return 0;
    }
    return s;
}

const char* const kVertex = R"(#version 330
void main()
{
    vec2 p = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2));
    gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
}
)";

const char* const kLoop = R"(
// ---- logic of the tile pass (fps_boost / sw::lights, REPORT 3.259) ----
uniform samplerBuffer sw_lamps;    // three texels per lamp: position + radius, colour + fog density, halo
uniform usamplerBuffer sw_tiles;   // per tile: first index, count; then the lamp indices
uniform vec4 sw_viewport;
uniform int sw_tiles_x;
uniform int sw_tile;
out vec4 sw_out;
void main()
{
    vec2 uv = (gl_FragCoord.xy - sw_viewport.xy) / sw_viewport.zw;
    screen_pos_out = vec4(uv * 2.0 - 1.0, 0.0, 1.0);
    log_z = 0.0;
    ivec2 t = ivec2(gl_FragCoord.xy - sw_viewport.xy) / sw_tile;
    int tile = t.y * sw_tiles_x + t.x;
    int first = int(texelFetch(sw_tiles, tile * 2).r);
    int count = int(texelFetch(sw_tiles, tile * 2 + 1).r);
    vec3 sum = vec3(0.0);
    if (count > 0)
    {
        float sw_depth = decode_depth_delinear(texture(gdepth, uv).r);
        vec3 sw_position = world_pos_from_depth(mat_view_proj_inverse, uv, sw_depth);
        vec3 sw_eye = sw_position - camera_position;
        vec3 sw_dir = sw_eye / length(sw_eye);
        for (int i = 0; i < count; ++i)
        {
            int l = int(texelFetch(sw_tiles, first + i).r);
            vec4 a = texelFetch(sw_lamps, l * 3);
            vec4 b = texelFetch(sw_lamps, l * 3 + 1);
            vec4 c = texelFetch(sw_lamps, l * 3 + 2);
            bool halo = c.x > 0.5;
            if (!(length(sw_position - a.xyz) <= a.w))
            {
                if (!halo) continue;
                float along = max(0.0, dot(a.xyz - camera_position, sw_dir));
                if (length(camera_position + along * sw_dir - a.xyz) >= a.w) continue;
            }
            light_pos_range = a;
            light_color = b.xyz;
            fog_density = b.w;
            is_render_halo = halo ? 1 : 0;
            sw_lamp_main();
            sum += color_out.rgb;
        }
    }
    sw_out = vec4(sum, 1.0);
}
)";

}  // namespace

// The game's light_omni.glslf as a function of one lamp, plus the tile loop. Public for the test (REPORT 3.259).
bool tiled_fragment_source(const std::string& omni, const std::wstring& folder, std::string& out, std::string& error) {
    std::string s = omni;
    struct Swap {
        const char* pattern;
        const char* with;
    };
    const Swap swaps[] = {
        {R"(uniform\s+vec4\s+light_pos_range\s*;)", "vec4 light_pos_range;"},
        {R"(uniform\s+vec3\s+light_color\s*;)", "vec3 light_color;"},
        {R"(uniform\s+float\s+fog_density\s*;)", "float fog_density;"},
        {R"(uniform\s+int\s+is_render_halo\s*;)", "int is_render_halo;"},
        {R"(\bin\s+float\s+log_z\s*;)", "float log_z;"},
        {R"(\bin\s+vec4\s+screen_pos_out\s*;)", "vec4 screen_pos_out;"},
        {R"(\bout\s+vec4\s+color_out\s*;)", "vec4 color_out;\nfloat sw_frag_depth;"},
        {R"(\bgl_FragDepth\s*=)", "sw_frag_depth ="},
        {R"(\bvoid\s+main\s*\(\s*\))", "void sw_lamp_main()"},
    };
    for (const Swap& w : swaps) {
        const std::regex re(w.pattern);
        const auto n = std::distance(std::sregex_iterator(s.begin(), s.end(), re), std::sregex_iterator());
        if (n != 1) {
            error = std::string("light_omni.glslf: '") + w.pattern + "' found " + std::to_string(n) + " times (not once)";
            return false;
        }
        s = std::regex_replace(s, re, w.with);
    }
    // #include "x" from the game's shader folder (one level; the three files light_omni needs include nothing)
    std::string body;
    std::istringstream lines(s);
    std::string line;
    const std::regex inc(R"(^\s*#include\s+"([^"]+)\")");
    while (std::getline(lines, line)) {
        std::smatch m;
        if (std::regex_search(line, m, inc)) {
            std::string text;
            const std::string name = m[1].str();
            if (!read_text(folder + L"\\" + std::wstring(name.begin(), name.end()), text)) {
                error = "cannot read the include " + name;
                return false;
            }
            if (text.find("#include") != std::string::npos) {
                error = "the include " + name + " includes another file";
                return false;
            }
            body += text + "\n";
        } else {
            body += line + "\n";
        }
    }
    out = "#version 330\n" + body + kLoop;
    return true;
}

namespace {

bool build(State& t) {
    Gl& g = t.gl;
    std::string omni, source, error;
    const std::wstring folder = shader_folder();
    if (!read_text(folder + L"\\light_omni.glslf", omni)) {
        t.why = "rom\\graphics\\shaders\\light_omni.glslf could not be read";
        return false;
    }
    if (!tiled_fragment_source(omni, folder, source, error)) {
        t.why = error;
        return false;
    }
    const GLuint vs = compile(g, kVertexShader, kVertex, error);
    if (!vs) {
        t.why = "vertex shader: " + error;
        return false;
    }
    const GLuint fs = compile(g, kFragmentShader, source, error);
    if (!fs) {
        g.DeleteShader(vs);
        t.why = "tile shader: " + error;
        return false;
    }
    t.program = g.CreateProgram();
    g.AttachShader(t.program, vs);
    g.AttachShader(t.program, fs);
    g.LinkProgram(t.program);
    g.DeleteShader(vs);
    g.DeleteShader(fs);
    GLint ok = 0;
    g.GetProgramiv(t.program, kLinkStatus, &ok);
    if (!ok) {
        t.why = "tile program: " + info_log(g, t.program, true);
        return false;
    }
    t.u_lamps = g.GetUniformLocation(t.program, "sw_lamps");
    t.u_tiles = g.GetUniformLocation(t.program, "sw_tiles");
    t.u_viewport = g.GetUniformLocation(t.program, "sw_viewport");
    t.u_tiles_x = g.GetUniformLocation(t.program, "sw_tiles_x");
    t.u_tile = g.GetUniformLocation(t.program, "sw_tile");
    g.GenVertexArrays(1, &t.vao);
    g.GenBuffers(1, &t.lamp_buf);
    g.GenBuffers(1, &t.tile_buf);
    g.GenTextures(1, &t.lamp_tex);
    g.GenTextures(1, &t.tile_tex);
    return t.vao && t.lamp_buf && t.tile_buf && t.lamp_tex && t.tile_tex;
}

// Every uniform of the tile program that the game's omni program also has gets the game's current value (samplers: the unit).
// false: a sampler of the game is on one of our two units.
bool copy_uniforms(Gl& g, GLuint mine, GLuint game) {
    bool ok = true;
    GLint count = 0;
    g.GetProgramiv(mine, kActiveUniforms, &count);
    for (GLint i = 0; i < count; ++i) {
        char name[128] = {};
        GLint size = 0;
        GLenum type = 0;
        g.GetActiveUniform(mine, static_cast<GLuint>(i), sizeof(name) - 1, nullptr, &size, &type, name);
        if (std::strncmp(name, "sw_", 3) == 0 || size != 1) continue;
        const GLint src = g.GetUniformLocation(game, name);
        const GLint dst = g.GetUniformLocation(mine, name);
        if (src < 0 || dst < 0) continue;
        float v[16] = {};
        GLint iv = 0;
        switch (type) {
            case kInt:
            case kSampler2D:
                g.GetUniformiv(game, src, &iv);
                g.Uniform1i(dst, iv);
                if (type == kSampler2D && (iv == kUnitLamps || iv == kUnitTiles)) ok = false;
                break;
            case kFloat: g.GetUniformfv(game, src, v); g.Uniform1fv(dst, 1, v); break;
            case kVec2: g.GetUniformfv(game, src, v); g.Uniform2fv(dst, 1, v); break;
            case kVec3: g.GetUniformfv(game, src, v); g.Uniform3fv(dst, 1, v); break;
            case kVec4: g.GetUniformfv(game, src, v); g.Uniform4fv(dst, 1, v); break;
            case kMat4: g.GetUniformfv(game, src, v); g.UniformMatrix4fv(dst, 1, 0, v); break;
            default: break;
        }
    }
    return ok;
}

// The inverse of a 4 x 4 matrix (Gauss-Jordan with pivoting, in doubles); false when it is singular.
bool invert4(const float in[16], double out[16]) {
    double a[4][8] = {};
    for (int c = 0; c < 4; ++c) {
        for (int r = 0; r < 4; ++r) a[r][c] = in[c * 4 + r];
        a[c][4 + c] = 1.0;
    }
    for (int c = 0; c < 4; ++c) {
        int pivot = c;
        for (int r = c + 1; r < 4; ++r)
            if (std::fabs(a[r][c]) > std::fabs(a[pivot][c])) pivot = r;
        if (!(std::fabs(a[pivot][c]) > 1e-30)) return false;
        if (pivot != c)
            for (int k = 0; k < 8; ++k) std::swap(a[c][k], a[pivot][k]);
        const double d = a[c][c];
        for (int k = 0; k < 8; ++k) a[c][k] /= d;
        for (int r = 0; r < 4; ++r) {
            if (r == c) continue;
            const double f = a[r][c];
            for (int k = 0; k < 8; ++k) a[r][k] -= f * a[c][k];
        }
    }
    for (int c = 0; c < 4; ++c)
        for (int r = 0; r < 4; ++r) out[c * 4 + r] = a[r][4 + c];
    return true;
}

// The pixel rectangle of a lamp's sphere (its bounding box projected); false = the whole screen (a corner behind the camera).
bool rect_of(const double m[16], const Lamp& l, const GLint vp[4], int& x0, int& y0, int& x1, int& y1) {
    double lo[2] = {1e30, 1e30}, hi[2] = {-1e30, -1e30};
    for (int k = 0; k < 8; ++k) {
        const double p[3] = {l.pos[0] + ((k & 1) ? l.range : -l.range), l.pos[1] + ((k & 2) ? l.range : -l.range),
                             l.pos[2] + ((k & 4) ? l.range : -l.range)};
        double c[4];
        for (int i = 0; i < 4; ++i) c[i] = m[0 * 4 + i] * p[0] + m[1 * 4 + i] * p[1] + m[2 * 4 + i] * p[2] + m[3 * 4 + i];
        if (!(c[3] > 1e-4)) return false;
        for (int i = 0; i < 2; ++i) {
            const double n = c[i] / c[3];
            lo[i] = std::min(lo[i], n);
            hi[i] = std::max(hi[i], n);
        }
    }
    x0 = static_cast<int>(std::floor((lo[0] * 0.5 + 0.5) * vp[2])) - 2;
    x1 = static_cast<int>(std::ceil((hi[0] * 0.5 + 0.5) * vp[2])) + 2;
    y0 = static_cast<int>(std::floor((lo[1] * 0.5 + 0.5) * vp[3])) - 2;
    y1 = static_cast<int>(std::ceil((hi[1] * 0.5 + 0.5) * vp[3])) + 2;
    return true;
}

}  // namespace

// ---- called from lights.cpp on the render thread ----

void tiles_begin() {
    State& t = g_t;
    t.recording = false;
    if (!g_tiled.load(std::memory_order_relaxed) || t.broken) return;
    if (!t.loaded) {
        t.loaded = true;
        if (!load_gl(t.gl)) {
            t.broken = true;
            t.why = "an OpenGL function is missing";
            return;
        }
        if (!build(t)) {
            t.broken = true;
            return;
        }
    }
    t.lamps.clear();
    t.recording = true;
}

bool tiles_record(const float* pos, const std::uint8_t* rec) {
    State& t = g_t;
    if (!t.recording || !pos || !rec) return false;
    Lamp l{};
    std::memcpy(l.pos, pos, sizeof l.pos);
    std::memcpy(&l.range, rec + 0x2c, 4);
    std::memcpy(l.color, rec + 0x20, sizeof l.color);
    std::memcpy(&l.fog, rec + 0x30, 4);
    l.halo = rec[0x38] ? 1.0f : 0.0f;
    if (!(l.range > 0) || !std::isfinite(l.range)) return true;   // the game's shader gives 0 for it
    t.lamps.push_back(l);
    return true;
}

void tiles_flush() {
    State& t = g_t;
    if (!t.recording) return;
    t.recording = false;
    ++s_passes;
    if (t.lamps.empty()) return;
    Gl& g = t.gl;
    GLint game = 0, vao = 0, active = 0, vp[4] = {};
    g.GetIntegerv(kCurrentProgram, &game);
    g.GetIntegerv(kViewport, vp);
    GLint src = 0, dst = 0;
    g.GetIntegerv(kBlendSrcRgb, &src);
    g.GetIntegerv(kBlendDstRgb, &dst);
    // REPORT 3.263: the game blends the omni pass with (SRC_ALPHA, ONE); its shader writes alpha 1, as the tile shader does, so that is
    // the same sum as (ONE, ONE)
    constexpr GLint kSrcAlpha = 0x0302;
    if (!g.IsEnabled(kBlend) || (src != static_cast<GLint>(kOne) && src != kSrcAlpha) || dst != static_cast<GLint>(kOne) || game <= 0 ||
        vp[2] <= 0 ||
        vp[3] <= 0) {
        // not the additive pass this was made for: the lamps of this pass are lost once, from now on the game draws them
        t.broken = true;
        t.why = "the omni pass is not additive here (blend " + std::to_string(src) + " / " + std::to_string(dst) + ")";
        return;
    }
    // REPORT 3.271: the view of the lamps is the inverse of mat_view_proj_inverse. mat_view_proj is not: the second omni loop (lamp type 1,
    // 0x6da8ad) passes the screen camera renderer + 0x2928 with a screen quad, so its lamps were projected off the screen and got no tile.
    float inverse[16] = {};
    double view_proj[16] = {};
    const GLint u_inv = g.GetUniformLocation(static_cast<GLuint>(game), "mat_view_proj_inverse");
    if (u_inv < 0) {
        t.broken = true;
        t.why = "the omni program has no mat_view_proj_inverse";
        return;
    }
    g.GetUniformfv(static_cast<GLuint>(game), u_inv, inverse);
    const bool have_view = invert4(inverse, view_proj);

    // tiles
    const int tx = (vp[2] + kTile - 1) / kTile, ty = (vp[3] + kTile - 1) / kTile, n = tx * ty;
    t.lists.resize(static_cast<std::size_t>(n));
    for (auto& v : t.lists) v.clear();
    long long full = 0;
    for (std::uint32_t i = 0; i < t.lamps.size(); ++i) {
        int x0 = 0, y0 = 0, x1 = vp[2], y1 = vp[3];
        if (!have_view || !rect_of(view_proj, t.lamps[i], vp, x0, y0, x1, y1)) {
            x0 = 0, y0 = 0, x1 = vp[2], y1 = vp[3];
            ++full;
        }
        const int a0 = std::max(0, x0 / kTile), a1 = std::min(tx - 1, x1 / kTile);
        const int b0 = std::max(0, y0 / kTile), b1 = std::min(ty - 1, y1 / kTile);
        for (int y = b0; y <= b1; ++y)
            for (int x = a0; x <= a1; ++x) t.lists[static_cast<std::size_t>(y * tx + x)].push_back(i);
    }
    t.tiles.assign(static_cast<std::size_t>(n) * 2, 0);
    std::uint32_t at = static_cast<std::uint32_t>(n) * 2;
    for (int k = 0; k < n; ++k) {
        t.tiles[static_cast<std::size_t>(k) * 2] = at;
        t.tiles[static_cast<std::size_t>(k) * 2 + 1] = static_cast<std::uint32_t>(t.lists[static_cast<std::size_t>(k)].size());
        at += static_cast<std::uint32_t>(t.lists[static_cast<std::size_t>(k)].size());
    }
    for (int k = 0; k < n; ++k) t.tiles.insert(t.tiles.end(), t.lists[static_cast<std::size_t>(k)].begin(), t.lists[static_cast<std::size_t>(k)].end());
    std::vector<float> lampdata(t.lamps.size() * 12);
    for (std::size_t i = 0; i < t.lamps.size(); ++i) {
        const Lamp& l = t.lamps[i];
        float* d = &lampdata[i * 12];
        d[0] = l.pos[0], d[1] = l.pos[1], d[2] = l.pos[2], d[3] = l.range;
        d[4] = l.color[0], d[5] = l.color[1], d[6] = l.color[2], d[7] = l.fog;
        d[8] = l.halo, d[9] = d[10] = d[11] = 0;
    }

    // state the game set and we touch
    GLint buf_binding = 0, tex_lamps_before = 0, tex_tiles_before = 0;
    g.GetIntegerv(kVertexArrayBinding, &vao);
    g.GetIntegerv(kActiveTexture, &active);
    g.GetIntegerv(kTextureBuffer, &buf_binding);
    const GLboolean depth = g.IsEnabled(kDepthTest), cull = g.IsEnabled(kCullFace);
    g.ActiveTexture(kTexture0 + kUnitLamps);
    g.GetIntegerv(kTextureBindingBuffer, &tex_lamps_before);
    g.ActiveTexture(kTexture0 + kUnitTiles);
    g.GetIntegerv(kTextureBindingBuffer, &tex_tiles_before);

    g.BindBuffer(kTextureBuffer, t.lamp_buf);
    g.BufferData(kTextureBuffer, static_cast<GLsizeiptr>(lampdata.size() * sizeof(float)), lampdata.data(), kStreamDraw);
    g.BindBuffer(kTextureBuffer, t.tile_buf);
    g.BufferData(kTextureBuffer, static_cast<GLsizeiptr>(t.tiles.size() * sizeof(std::uint32_t)), t.tiles.data(), kStreamDraw);
    g.ActiveTexture(kTexture0 + kUnitLamps);
    g.BindTexture(kTextureBuffer, t.lamp_tex);
    g.TexBuffer(kTextureBuffer, kRgba32f, t.lamp_buf);
    g.ActiveTexture(kTexture0 + kUnitTiles);
    g.BindTexture(kTextureBuffer, t.tile_tex);
    g.TexBuffer(kTextureBuffer, kR32ui, t.tile_buf);

    g.UseProgram(t.program);
    const bool units_free = copy_uniforms(g, t.program, static_cast<GLuint>(game));
    g.Uniform1i(t.u_lamps, kUnitLamps);
    g.Uniform1i(t.u_tiles, kUnitTiles);
    const float viewport[4] = {static_cast<float>(vp[0]), static_cast<float>(vp[1]), static_cast<float>(vp[2]), static_cast<float>(vp[3])};
    g.Uniform4fv(t.u_viewport, 1, viewport);
    g.Uniform1i(t.u_tiles_x, tx);
    g.Uniform1i(t.u_tile, kTile);
    if (depth) g.Disable(kDepthTest);
    if (cull) g.Disable(kCullFace);
    g.BindVertexArray(t.vao);
    if (units_free) {
        g.DrawArrays(kTriangles, 0, 3);
    } else {
        t.broken = true;
        t.why = "a G-buffer texture of the game is on texture unit 14 or 15";
    }

    // back as it was
    g.BindVertexArray(static_cast<GLuint>(vao));
    if (cull) g.Enable(kCullFace);
    if (depth) g.Enable(kDepthTest);
    g.UseProgram(static_cast<GLuint>(game));
    g.ActiveTexture(kTexture0 + kUnitTiles);
    g.BindTexture(kTextureBuffer, static_cast<GLuint>(tex_tiles_before));
    g.ActiveTexture(kTexture0 + kUnitLamps);
    g.BindTexture(kTextureBuffer, static_cast<GLuint>(tex_lamps_before));
    g.BindBuffer(kTextureBuffer, static_cast<GLuint>(buf_binding));
    g.ActiveTexture(static_cast<GLenum>(active));

    s_frames++;
    s_lamps += static_cast<long long>(t.lamps.size());
    s_entries += static_cast<long long>(t.tiles.size()) - static_cast<long long>(n) * 2;
    s_full += full;
}

bool tiles_recording() { return g_t.recording; }

void set_tiled(bool on) { g_tiled = on; }

TileStats tile_stats() {
    TileStats s;
    s.on = g_tiled.load() && !g_t.broken;
    s.why = g_t.broken ? g_t.why : std::string();
    s.passes = s_passes.exchange(0);
    s.drawn = s_frames.exchange(0);
    s.lamps = s_lamps.exchange(0);
    s.entries = s_entries.exchange(0);
    s.full_screen = s_full.exchange(0);
    return s;
}

}  // namespace sw::lights
