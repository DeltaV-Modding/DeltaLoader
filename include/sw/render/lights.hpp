// lights.hpp - the lamps of the deferred renderer drawn only where they can reach (REPORT 3.231).
//
// What is proven (dumpbin of 1.15.27):
//   * renderer_draw_frame draws every point light as a sphere mesh: the loop at 0x6da680 walks the light list of the frame state
//     (+0x558), takes the omni lights (type [rec] == 0, enabled byte [rec + 0x1c]) and calls 0x688730(shader, sphere mesh, model
//     matrix, float3 position, light record) once per light - the uniforms are the position and radius [rec + 0x2c], the colour
//     [rec + 0x20..0x28] and [rec + 0x30], then one glDrawElements of the sphere. Spot lights go the same way through 0x689ac0
//     (loop at 0x6dac35, shader renderer + 0x1bd8).
//   * before each draw the loop compares radius^2 * k with the camera's distance (0x6da6ec..0x6da70a): OUTSIDE the light's sphere
//     it switches the depth test on (0x1bde00(state, 1, 0)); INSIDE it switches the depth test OFF (0x1bde00(state, 0, 0)) and
//     culls the other faces (0x1bddb0), so the far side of the sphere is drawn over the WHOLE screen. The game's depth function is
//     the standard GL_LESS (glDepthFunc(0x201) at 0x1bd9ea), depth writes are off in the pass.
//   * In a hangar the camera is inside the sphere of nearly every ceiling lamp: each lamp becomes a full-screen pass of the
//     lighting shader. That is the frame cost players see under lamps.
// The fix: at the entry of the two draw functions, when the depth test is off (the "inside" case), it is switched on with
// GL_GEQUAL for that one draw and put back afterwards. The far side of the sphere then passes only where the scene surface lies
// in front of it - inside the light's reach. Pixels beyond the radius (the far wall of a big hangar, the sky through the door)
// are rejected by the depth test before the lighting shader runs. The picture does not change: a pixel beyond the radius gets
// no light from that lamp anyway.
//
// NOT proven: that the framebuffer of the light pass holds the scene depth in every case (the outside case depends on it, so it
// does in that case); how much it saves in a given hangar (measured only in the game). Not run in the game.
#pragma once

#include <cstdint>
#include <string>

namespace sw::lights {

struct Config {
    bool depth_bounds = true;   // inside a light: depth test GL_GEQUAL instead of none
    int volume_budget = -1;     // light volumes (the haze around a lamp) drawn per frame: -1 all, 0 none, n the first n
    bool gpu_timing = true;     // GPU time of each light pass (GL_TIMESTAMP queries), read 3 frames later
    int volume_steps = 0;       // the ray-march steps of a spot light volume: 0 the game's setting, n at most n (REPORT 3.235)
    bool tiled = false;         // the omni lamps of a pass in one screen pass over tiles (REPORT 3.259)
};

// The spot light volumes (light_spot_volume.glslf) march num_sample_steps samples along every view ray - with a shadow, an IES and a
// water lookup per step - and with the camera inside a cone that is every pixel of the screen: 14 - 16 ms of GPU time with 8 spot
// lamps in the game test of 2026-11-21. num_sample_steps is the graphics setting [settings + 0xe8], read at 0x6dcfe7
// (mov eax, [r12 + 0xe8]; mov [rsp + 0x38], eax: the 8th argument of the pass begin 0x68a590, which sets the uniform at 0x68a744).
// set_volume_steps() points those 12 bytes at a stub near the image that keeps min(game, cap). The noise offset of the shader
// (rand(tex_coord) * step) hides the coarser steps; the look is a little grainier. game_volume_steps() is the setting read last.
inline constexpr std::uint32_t kRvaVolumeStepsRead = 0x6dcfe7;
inline constexpr unsigned char kVolumeStepsRead[12] = {0x41, 0x8b, 0x84, 0x24, 0xe8, 0x00, 0x00, 0x00, 0x89, 0x44, 0x24, 0x38};
bool set_volume_steps(int cap);   // 0: the game's own number; false when the place does not match
int game_volume_steps();          // -1 until the pass ran once

// The four light passes of renderer_draw_frame (REPORT 3.231a). Each starts with its begin function (shader bound, uniforms
// of the view) and ends with 0x678e60 (the shader's end); the per-light functions draw one lamp each.
//   omni          begin 0x688470, per lamp 0x688730   (two loops: the lamps of type 0 and of type 1)
//   spot          begin 0x689850, per lamp 0x689ac0
//   omni volume   begin 0x688c00, per lamp 0x688e20   (two loops, into the targets renderer + 0x2850 / + 0x2928)
//   spot volume   begin 0x68a590, per lamp 0x68a7a0   (then composited by renderer + 0x1d30)
// The volume passes run only when the byte [settings + 0xd9] is set (0x6dcc7e, 0x6dcfa4).
enum class Pass : int { omni = 0, spot = 1, omni_volume = 2, spot_volume = 3 };
inline constexpr int kPasses = 4;
const char* pass_name(Pass p);
struct PassTiming {
    double gpu_ms = 0;            // average GPU time per frame in the last window
    double lamps = 0;             // average lamps drawn per frame
    double skipped = 0;           // average lamps skipped by the budget per frame
};
// Averages since the last call (call it every few seconds).
void take_timing(PassTiming out[kPasses], double& frames);
void set_volume_budget(int budget);

// Hooks the two per-light draw functions (client only; refuses when their first bytes differ).
bool install(const Config& config, std::string& error);
void uninstall();
void set_depth_bounds(bool on);

// ---- Tiled omni lamps (REPORT 3.259) ----
// The game draws each omni lamp as a sphere with light_omni.glslf: every lamp reads the G-buffer and blends into the target again (with
// the camera inside the sphere over the whole screen) - the cost on a weak graphics card is the memory traffic, lamp after lamp. With
// tiles the per-lamp function only records the lamp (position, radius, colour, fog density, halo); at the end of the pass one triangle
// over the screen loops, per 32 x 32 pixel tile, over the lamps whose sphere can reach the tile. The light of a lamp is the game's code:
// light_omni.glslf is read from rom\graphics\shaders at run time and its main() is called once per lamp with the lamp's four uniforms
// as globals. A lamp is left out of a pixel only where the game's shader gives exactly 0 for it. Needs the pass hooks (install_passes).
// Off by itself when the game's shader cannot be turned into the function, does not compile, or the pass is not additive (ONE, ONE);
// the reason is in tile_stats().why. Not run in the game.
void set_tiled(bool on);
struct TileStats {
    bool on = false;
    std::string why;              // why the tiles are off after a refusal (empty while on or never tried)
    long long passes = 0;         // omni passes seen since the last call
    long long drawn = 0;          // of them drawn by tiles
    long long lamps = 0;          // lamps in them
    long long entries = 0;        // tile entries (lamp x tile)
    long long full_screen = 0;    // lamps whose sphere reached behind the camera (all tiles)
};
TileStats tile_stats();   // counters since the last call
// The game's light_omni.glslf text made into the tile shader (folder: where its #include files are). For the test.
bool tiled_fragment_source(const std::string& omni, const std::wstring& folder, std::string& out, std::string& error);
// internal: called by the pass hooks and the omni detour on the render thread
void tiles_begin();
bool tiles_record(const float* pos, const std::uint8_t* rec);
void tiles_flush();
bool tiles_recording();

struct Stats {
    std::uint64_t omni = 0, spot = 0;   // lights drawn
    std::uint64_t bounded = 0;          // of them drawn with the depth bound (camera inside)
};
Stats stats();

inline constexpr std::uint32_t kRvaBegin[kPasses] = {0x688470, 0x689850, 0x688c00, 0x68a590};
inline constexpr std::uint32_t kRvaLamp[kPasses] = {0x688730, 0x689ac0, 0x688e20, 0x68a7a0};
inline constexpr std::uint32_t kRvaPassEnd = 0x678e60;
inline constexpr std::uint32_t kRvaDrawOmni = 0x688730;
inline constexpr std::uint32_t kRvaDrawSpot = 0x689ac0;
// both start with: mov [rsp+8],rbx / mov [rsp+10h],rbp / mov [rsp+18h],rsi / push rdi
inline constexpr unsigned char kDrawPrologue[16] = {0x48, 0x89, 0x5c, 0x24, 0x08, 0x48, 0x89, 0x6c,
                                                     0x24, 0x10, 0x48, 0x89, 0x74, 0x24, 0x18, 0x57};

}  // namespace sw::lights
