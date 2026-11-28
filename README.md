<div align="center">

# DeltaLoader native mod SDK

**Build your own C++ mods for _Stormworks: Build and Rescue_ and run them with the DeltaLoader.**

<a href="https://discord.gg/HH3ezeD8BD"><img src=".github/badges/discord.svg" alt="Discord: join us" height="28"></a>
<a href="https://stormworks-tools.com/"><img src=".github/badges/website.svg" alt="Website: stormworks-tools.com" height="28"></a>
<a href="https://deltav-modding.github.io/DeltaLoader/"><img src=".github/badges/docs.svg" alt="Docs: read online" height="28"></a>
<a href="https://stormworks-tools.com/download"><img src=".github/badges/launcher.svg" alt="Launcher: download" height="28"></a>
<br>
<img src=".github/badges/game.svg" alt="Stormworks 1.15.27" height="28">
<img src=".github/badges/platform.svg" alt="Platform: Windows x64" height="28">
<img src=".github/badges/sdk.svg" alt="SDK: C++17" height="28">
<a href="LICENSE"><img src=".github/badges/license.svg" alt="License: DeltaLoader SDK 2.0" height="28"></a>

[Discord](https://discord.gg/HH3ezeD8BD) · [Website](https://stormworks-tools.com/) · [Documentation](https://deltav-modding.github.io/DeltaLoader/) · [Mods](https://stormworks-tools.com/mods) · [Server loader](https://stormworks-tools.com/server)

</div>

---

Welcome! This is the source code that lets you build your own mods for the DeltaLoader. Most of it was written by Malionaro
(basically everything); the example mod was written by Shayans.

## What you can do with it

| Area | Headers |
|---|---|
| The mod skeleton, hooks, the game's functions by name | `core/mod.hpp`, `core/hook.hpp`, `core/runtime.hpp`, `core/game.hpp`, `core/events.hpp` |
| World, islands, tiles, your own start card | `world/world.hpp`, `world/tiles.hpp`, `world/start_tiles.hpp` |
| Vehicles, physics, weather, audio | `world/vehicle.hpp`, `world/physics.hpp`, `world/weather.hpp`, `world/audio.hpp` |
| Input, network | `ui/input.hpp`, `net/network.hpp` |
| Graphics: the render pipeline, finding shader programs, copying their uniforms, building and drawing your own full-screen pass, your own uniforms and textures | `render/render.hpp`, `render/shader.hpp` |
| Shader `#define` settings, GLSL 460, rebuilding shaders while the game runs | `render/shader_build.hpp` |
| **Post-processing effects** over the finished picture (a small `.glsl` file per effect) | `render/postfx.hpp` |
| Where clouds appear | `world/clouds.hpp` |
| Textures, meshes, flags, map icons, the user interface | `render/textures.hpp`, `render/mesh.hpp`, `render/flags.hpp`, `render/mapicons.hpp`, `ui/ui.hpp` |
| **Mod services:** your mod's health in the menu, settings with defaults and bounds, work on the game or render thread, needing other mods | `services/mod_status.hpp`, `services/mod_store.hpp`, `services/tasks.hpp`, `services/services.hpp` |
| Windows of your mod in the game's look (buttons, toggles), a diagnostics report | `ui/ui_kit.hpp`, `ui/panel.hpp`, `services/diagnostics.hpp` |
| Messages between the mods of a server and its players (experimental) | `net/peer.hpp` |
| The dedicated server: the same mod runs on `server64.exe` | `core/runtime.hpp` (addresses translated) |

The headers are in `include/sw/<area>/` (`core`, `render`, `world`, `ui`, `net`, `services`, and `generated` for the tables made
from the mapping); the sources are in `src/<area>/`. `#include "sw/api.hpp"` brings in everything. Every header says in its first
lines what is proven and what is not. The full API reference is in the
[documentation](https://deltav-modding.github.io/DeltaLoader/reference/overview/).

## Ready-made mods in this repository

| Target | What it does |
|---|---|
| `delta_example` (`examples/example_mod`) | The example mod - start here. |
| `shader_config` (`examples/shader_config`) | Shader `#define` settings and the GLSL version from an ini file, applied while the game runs (Ctrl+F8); post-processing effects from its 13 presets (`presets.hpp`) and your own `.glsl` files (Ctrl+F7). |
| `cloud_control` (`examples/cloud_control`) | Decide where clouds appear, from an ini file (Ctrl+F9). |

Players: see [Shader settings and clouds](https://deltav-modding.github.io/DeltaLoader/players/shaders-and-clouds/).

## Requirements

- Windows x64
- CMake 3.20 or newer
- Visual Studio 2022 with the C++ workload (MSVC)

## Build

```powershell
.\build_mod.ps1
```

The DLLs are in `build-mod\Release`.

## Add a mod

Add a `.cpp` file with `#include "sw/core/mod.hpp"`, `SW_MOD("your_mod")`, `sw_mod_start()` and `sw_mod_stop()`, then register it
in `CMakeLists.txt`:

```cmake
sw_add_mod(your_mod mods/your_mod/mod.cpp)
```

The [first mod guide](https://deltav-modding.github.io/DeltaLoader/developer/first-mod/) walks through it. When it works,
publish it on [stormworks-tools.com](https://stormworks-tools.com/) so players can install it with one click in the launcher.

## Moving to the new layout

The SDK was ordered by area. A mod written for the old flat layout needs three changes:

1. **Include paths.** `#include "sw/api.hpp"` did not move. Every other header moved into its area folder:

<details>
<summary>All old and new include paths</summary>

| Old | New |
|---|---|
| `sw/active_map.hpp` | `sw/core/active_map.hpp` |
| `sw/audio.hpp` | `sw/world/audio.hpp` |
| `sw/camera.hpp` | `sw/render/camera.hpp` |
| `sw/clouds.hpp` | `sw/world/clouds.hpp` |
| `sw/console.hpp` | `sw/core/console.hpp` |
| `sw/diagnostics.hpp` | `sw/services/diagnostics.hpp` |
| `sw/discord.hpp` | `sw/services/discord.hpp` |
| `sw/events.hpp` | `sw/core/events.hpp` |
| `sw/flags.hpp` | `sw/render/flags.hpp` |
| `sw/game.hpp` | `sw/core/game.hpp` |
| `sw/game_state.hpp` | `sw/world/game_state.hpp` |
| `sw/generated_audio.hpp` | `sw/generated/audio.hpp` |
| `sw/generated_components.hpp` | `sw/generated/components.hpp` |
| `sw/generated_events.hpp` | `sw/generated/events.hpp` |
| `sw/generated_game_state.hpp` | `sw/generated/game_state.hpp` |
| `sw/generated_gl.hpp` | `sw/generated/gl.hpp` |
| `sw/generated_input.hpp` | `sw/generated/input.hpp` |
| `sw/generated_lua_api.hpp` | `sw/generated/lua_api.hpp` |
| `sw/generated_map.hpp` | `sw/generated/map.hpp` |
| `sw/generated_network2.hpp` | `sw/generated/network2.hpp` |
| `sw/generated_packet_fields.hpp` | `sw/generated/packet_fields.hpp` |
| `sw/generated_packets.hpp` | `sw/generated/packets.hpp` |
| `sw/generated_render.hpp` | `sw/generated/render.hpp` |
| `sw/generated_server_map.hpp` | `sw/generated/server_map.hpp` |
| `sw/generated_settings.hpp` | `sw/generated/settings.hpp` |
| `sw/generated_settings_map.hpp` | `sw/generated/settings_map.hpp` |
| `sw/generated_symbols.hpp` | `sw/generated/symbols.hpp` |
| `sw/generated_vehicle.hpp` | `sw/generated/vehicle.hpp` |
| `sw/generated_weather.hpp` | `sw/generated/weather.hpp` |
| `sw/hook.hpp` | `sw/core/hook.hpp` |
| `sw/input.hpp` | `sw/ui/input.hpp` |
| `sw/instances.hpp` | `sw/core/instances.hpp` |
| `sw/lights.hpp` | `sw/render/lights.hpp` |
| `sw/mapicons.hpp` | `sw/render/mapicons.hpp` |
| `sw/mesh.hpp` | `sw/render/mesh.hpp` |
| `sw/mod.hpp` | `sw/core/mod.hpp` |
| `sw/mod_status.hpp` | `sw/services/mod_status.hpp` |
| `sw/mod_store.hpp` | `sw/services/mod_store.hpp` |
| `sw/net_blocks.hpp` | `sw/net/net_blocks.hpp` |
| `sw/network.hpp` | `sw/net/network.hpp` |
| `sw/obj.hpp` | `sw/core/obj.hpp` |
| `sw/overlay.hpp` | `sw/services/overlay.hpp` |
| `sw/panel.hpp` | `sw/ui/panel.hpp` |
| `sw/pe_file.hpp` | `sw/core/pe_file.hpp` |
| `sw/peer.hpp` | `sw/net/peer.hpp` |
| `sw/physics.hpp` | `sw/world/physics.hpp` |
| `sw/postfx.hpp` | `sw/render/postfx.hpp` |
| `sw/process.hpp` | `sw/core/process.hpp` |
| `sw/protos.hpp` | `sw/core/protos.hpp` |
| `sw/render.hpp` | `sw/render/render.hpp` |
| `sw/runtime.hpp` | `sw/core/runtime.hpp` |
| `sw/services.hpp` | `sw/services/services.hpp` |
| `sw/settings.hpp` | `sw/core/settings.hpp` |
| `sw/sha256.hpp` | `sw/core/sha256.hpp` |
| `sw/shader.hpp` | `sw/render/shader.hpp` |
| `sw/shader_build.hpp` | `sw/render/shader_build.hpp` |
| `sw/signature.hpp` | `sw/core/signature.hpp` |
| `sw/start_tiles.hpp` | `sw/world/start_tiles.hpp` |
| `sw/target.hpp` | `sw/core/target.hpp` |
| `sw/tasks.hpp` | `sw/services/tasks.hpp` |
| `sw/textures.hpp` | `sw/render/textures.hpp` |
| `sw/tiles.hpp` | `sw/world/tiles.hpp` |
| `sw/trees.hpp` | `sw/world/trees.hpp` |
| `sw/ui.hpp` | `sw/ui/ui.hpp` |
| `sw/ui_kit.hpp` | `sw/ui/ui_kit.hpp` |
| `sw/vehicle.hpp` | `sw/world/vehicle.hpp` |
| `sw/vfs.hpp` | `sw/services/vfs.hpp` |
| `sw/views.hpp` | `sw/ui/views.hpp` |
| `sw/weather.hpp` | `sw/world/weather.hpp` |
| `sw/world.hpp` | `sw/world/world.hpp` |

</details>

2. **Post-processing presets.** `sw::postfx::presets()` and `sw::postfx::add_preset()` are gone; the 13 effects are plain GLSL text in
   `examples/shader_config/presets.hpp`. Copy the ones you want and pass them to `sw::postfx::add(name, source)`.
3. **Uniforms of the light program.** An `hdr` effect gets the uniforms of the game's `light` program (`sun_light_direction` and so on)
   only when its source has the line `#pragma uniforms light`. Finding a program by its uniforms and copying uniforms between programs
   are now part of `sw/render/render.hpp` (`find_program`, `light_program`, `copy_uniforms`) and can be used without post-processing.

## Support

Questions, bugs or ideas? Join us on [**Discord**](https://discord.gg/HH3ezeD8BD) - we are happy to help. Bugs and feature
requests can also go into the [issues](https://github.com/DeltaV-Modding/DeltaLoader/issues).

## License

DeltaLoader Native Mod SDK License 2.0 - see [LICENSE](LICENSE).

Stormworks: Build and Rescue is a game by Geometa. This project is not affiliated with or endorsed by Geometa.
