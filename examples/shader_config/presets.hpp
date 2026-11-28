// shader_config/presets.hpp - the ready-made post-processing effects of this example mod (REPORT 3.312, SDK issue #33).
//
// They were built into the library (sw::postfx::presets / add_preset) and are plain GLSL for sw::postfx::add() now: copy one, change
// it, or add your own. A line `#pragma stage hdr` puts an effect before the tonemap; `#pragma uniforms light` (sun_rays) asks for the
// uniforms of the game's light shader.
#pragma once

#include <string>
#include <vector>

namespace shader_config {

struct Preset {
    const char* name;
    const char* about;     // one line, with the uniforms
    const char* source;    // the GLSL (with its #pragma lines)
};

inline const std::vector<Preset> kPresets = {
    {"vignette", "screen: darker corners - u_amount 0.35, u_softness 0.45",
     R"(uniform float u_amount = 0.35;
uniform float u_softness = 0.45;
vec4 effect(vec4 color, vec2 uv) {
    vec2 d = uv - 0.5;
    d.x *= u_resolution.x / u_resolution.y;
    float v = smoothstep(0.75, 0.75 - u_softness, length(d));
    return vec4(color.rgb * mix(1.0 - u_amount, 1.0, v), 1.0);
}
)"},
    {"sharpen", "screen: sharper edges - u_amount 0.4 (0 = off, 1 = strong)",
     R"(uniform float u_amount = 0.4;
vec4 effect(vec4 color, vec2 uv) {
    vec2 t = texel();
    vec3 blur = (scene(uv + vec2(t.x, 0.0)).rgb + scene(uv - vec2(t.x, 0.0)).rgb +
                 scene(uv + vec2(0.0, t.y)).rgb + scene(uv - vec2(0.0, t.y)).rgb) * 0.25;
    return vec4(clamp(color.rgb + (color.rgb - blur) * u_amount * 2.0, 0.0, 1.0), 1.0);
}
)"},
    {"cas", "screen: contrast adaptive sharpening (sharpens soft areas more than hard edges) - u_amount 0.5",
     R"(uniform float u_amount = 0.5;
vec4 effect(vec4 color, vec2 uv) {
    vec2 t = texel();
    vec3 a = scene(uv + vec2(0.0, t.y)).rgb, b = scene(uv - vec2(t.x, 0.0)).rgb;
    vec3 d = scene(uv + vec2(t.x, 0.0)).rgb, e = scene(uv - vec2(0.0, t.y)).rgb;
    vec3 mn = min(min(min(a, b), min(d, e)), color.rgb);
    vec3 mx = max(max(max(a, b), max(d, e)), color.rgb);
    vec3 amp = sqrt(clamp(min(mn, 1.0 - mx) / max(mx, 1e-4), 0.0, 1.0));
    vec3 w = -amp / mix(8.0, 5.0, clamp(u_amount, 0.0, 1.0));
    vec3 c = ((a + b + d + e) * w + color.rgb) / (1.0 + 4.0 * w);
    return vec4(clamp(c, 0.0, 1.0), 1.0);
}
)"},
    {"fxaa", "screen: fast anti-aliasing of edges (FXAA-style, on the final picture) - u_amount 0.75",
     R"(uniform float u_amount = 0.75;
float luma(vec3 c) { return dot(c, vec3(0.299, 0.587, 0.114)); }
vec4 effect(vec4 color, vec2 uv) {
    vec2 t = texel();
    float nw = luma(scene(uv + vec2(-t.x, t.y)).rgb), ne = luma(scene(uv + vec2(t.x, t.y)).rgb);
    float sw = luma(scene(uv + vec2(-t.x, -t.y)).rgb), se = luma(scene(uv + vec2(t.x, -t.y)).rgb);
    float m = luma(color.rgb);
    float lo = min(m, min(min(nw, ne), min(sw, se))), hi = max(m, max(max(nw, ne), max(sw, se)));
    if (hi - lo < max(0.0312, hi * 0.125)) return color;
    vec2 dir = vec2(-((nw + ne) - (sw + se)), (nw + sw) - (ne + se));
    float reduce = max((nw + ne + sw + se) * 0.03125, 1.0 / 128.0);
    dir = clamp(dir / (min(abs(dir.x), abs(dir.y)) + reduce), -8.0, 8.0) * t;
    vec3 a = 0.5 * (scene(uv - dir / 6.0).rgb + scene(uv + dir / 6.0).rgb);
    vec3 b = a * 0.5 + 0.25 * (scene(uv - dir * 0.5).rgb + scene(uv + dir * 0.5).rgb);
    float lb = luma(b);
    vec3 r = (lb < lo || lb > hi) ? a : b;
    return vec4(mix(color.rgb, r, u_amount), 1.0);
}
)"},
    {"saturation", "screen: colour strength - u_amount 1.2 (0 = grey, 1 = unchanged)",
     R"(uniform float u_amount = 1.2;
vec4 effect(vec4 color, vec2 uv) {
    float grey = dot(color.rgb, vec3(0.2126, 0.7152, 0.0722));
    return vec4(clamp(mix(vec3(grey), color.rgb, u_amount), 0.0, 1.0), 1.0);
}
)"},
    {"contrast", "screen: contrast and brightness - u_contrast 1.1, u_brightness 0.0",
     R"(uniform float u_contrast = 1.1;
uniform float u_brightness = 0.0;
vec4 effect(vec4 color, vec2 uv) {
    return vec4(clamp((color.rgb - 0.5) * u_contrast + 0.5 + u_brightness, 0.0, 1.0), 1.0);
}
)"},
    {"color_grade", "screen: lift / gamma / gain per colour and white balance - u_lift 0 0 0, u_gamma 1 1 1, u_gain 1 1 1, u_temperature 0 (-1 cool .. 1 warm)",
     R"(uniform vec3 u_lift = vec3(0.0);
uniform vec3 u_gamma = vec3(1.0);
uniform vec3 u_gain = vec3(1.0);
uniform float u_temperature = 0.0;
vec4 effect(vec4 color, vec2 uv) {
    vec3 c = color.rgb * u_gain + u_lift * (1.0 - color.rgb);
    c = pow(max(c, 0.0), 1.0 / max(u_gamma, vec3(0.01)));
    c *= vec3(1.0 + 0.1 * u_temperature, 1.0, 1.0 - 0.1 * u_temperature);
    return vec4(clamp(c, 0.0, 1.0), 1.0);
}
)"},
    {"tint", "screen: colour tint - u_color 1.0 0.97 0.92 multiplies the picture, u_amount 1.0",
     R"(uniform vec3 u_color = vec3(1.0, 0.97, 0.92);
uniform float u_amount = 1.0;
vec4 effect(vec4 color, vec2 uv) {
    return vec4(mix(color.rgb, color.rgb * u_color, u_amount), 1.0);
}
)"},
    {"grain", "screen: film grain - u_amount 0.04",
     R"(uniform float u_amount = 0.04;
float hash(vec2 p) { return fract(sin(dot(p, vec2(12.9898, 78.233))) * 43758.5453); }
vec4 effect(vec4 color, vec2 uv) {
    float n = hash(uv * u_resolution + vec2(float(u_frame % 997), u_time)) - 0.5;
    return vec4(clamp(color.rgb + n * u_amount, 0.0, 1.0), 1.0);
}
)"},
    {"chromatic_aberration", "screen: colour fringes towards the edges - u_amount 1.5 (pixels at the corner)",
     R"(uniform float u_amount = 1.5;
vec4 effect(vec4 color, vec2 uv) {
    vec2 d = (uv - 0.5) * 2.0 * texel() * u_amount;
    return vec4(scene(uv + d).r, color.g, scene(uv - d).b, 1.0);
}
)"},
    {"exposure", "hdr: brightness of the scene before the tonemap, HUD untouched - u_exposure 1.0 (2.0 = one stop brighter)",
     R"(#pragma stage hdr
uniform float u_exposure = 1.0;
vec4 effect(vec4 color, vec2 uv) {
    return vec4(color.rgb * u_exposure, color.a);
}
)"},
    {"bloom", "hdr: glow around bright parts of the scene (sun, lights), before the tonemap - u_threshold 1.0, u_amount 0.15, u_radius 6 (pixels)",
     R"(#pragma stage hdr
uniform float u_threshold = 1.0;
uniform float u_amount = 0.15;
uniform float u_radius = 6.0;
vec3 bright(vec2 uv) { vec3 c = scene(uv).rgb; return max(c - vec3(u_threshold), 0.0); }
vec4 effect(vec4 color, vec2 uv) {
    vec2 t = texel() * u_radius;
    vec3 sum = vec3(0.0);
    float w = 0.0;
    for (int i = -3; i <= 3; ++i)
        for (int j = -3; j <= 3; ++j) {
            float k = exp(-float(i * i + j * j) / 8.0);
            sum += bright(uv + vec2(float(i), float(j)) * t) * k;
            w += k;
        }
    return vec4(color.rgb + sum / w * u_amount * 8.0, color.a);
}
)"},
    {"sun_rays", "hdr: light shafts from the sun over everything (ocean and glass included) - u_amount 0.35, u_decay 0.96, u_samples 48; uses the game's sun_light_direction and matrices",
     R"(#pragma stage hdr
#pragma uniforms light
#include "depth_utils.glslh"
uniform float u_amount = 0.35;
uniform float u_decay = 0.96;
uniform int u_samples = 48;
uniform vec3 sun_light_direction;       // copied from the game's light shader; points away from the sun
uniform vec3 sun_light_color;
uniform mat4 mat_view_proj_inverse;
float sky(vec2 uv) { return decode_depth_linear(texture(u_depth, uv).r) > 20000.0 ? 1.0 : 0.0; }
vec4 effect(vec4 color, vec2 uv) {
    mat4 vp = inverse(mat_view_proj_inverse);
    vec4 cam = mat_view_proj_inverse * vec4(0.0, 0.0, -1.0, 1.0);
    vec4 sp = vp * vec4(cam.xyz / cam.w + normalize(-sun_light_direction) * 10000.0, 1.0);
    if (sp.w <= 0.0) return color;              // the sun is behind the camera
    vec2 sun = sp.xy / sp.w * 0.5 + 0.5;
    vec2 dstep = (sun - uv) / float(u_samples);
    vec2 p = uv;
    float w = 1.0, sum = 0.0;
    for (int i = 0; i < 128; ++i) {
        if (i >= u_samples) break;
        p += dstep;
        sum += sky(clamp(p, vec2(0.0), vec2(1.0))) * w;
        w *= u_decay;
    }
    float fade = clamp(1.0 - length((sun - 0.5) * vec2(u_resolution.x / u_resolution.y, 1.0)), 0.0, 1.0);
    return vec4(color.rgb + sun_light_color * sum / float(u_samples) * u_amount * fade, color.a);
}
)"},
};

inline const Preset* find_preset(const std::string& name) {
    for (const Preset& p : kPresets)
        if (name == p.name) return &p;
    return nullptr;
}

}  // namespace shader_config
