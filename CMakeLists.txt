# The DeltaLoader mod SDK. Written by work/sdk_gate.js --sync of the private repo from docs/sdk_public.txt - do not edit by hand.
cmake_minimum_required(VERSION 3.20)
project(DeltaLoaderModSDK LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# The library: include/sw/<area>/*.hpp, src/<area>/*.cpp. #include "sw/api.hpp" brings in every header.
add_library(swbridge STATIC
    # core
    src/core/api.cpp src/core/console.cpp src/core/events.cpp src/core/game.cpp
    src/core/hook.cpp src/core/instances.cpp src/core/pe_file.cpp src/core/process.cpp
    src/core/registry.cpp src/core/runtime.cpp src/core/settings.cpp src/core/sha256.cpp
    src/core/signature.cpp
    # net
    src/net/network.cpp src/net/peer.cpp
    # render
    src/render/camera.cpp src/render/flags.cpp src/render/image_load.cpp src/render/light_tiles.cpp
    src/render/lights.cpp src/render/mapicons.cpp src/render/mesh.cpp src/render/postfx.cpp
    src/render/render.cpp src/render/shader_build.cpp src/render/textures.cpp
    # services
    src/services/diagnostics.cpp src/services/discord.cpp src/services/mod_status.cpp src/services/mod_store.cpp
    src/services/overlay.cpp src/services/services.cpp src/services/tasks.cpp src/services/vfs.cpp
    # ui
    src/ui/input.cpp src/ui/panel.cpp src/ui/ui.cpp src/ui/ui_kit.cpp
    # world
    src/world/audio.cpp src/world/clouds.cpp src/world/game_state.cpp src/world/physics.cpp
    src/world/start_tiles.cpp src/world/tiles.cpp src/world/trees.cpp src/world/vehicle.cpp
    src/world/weather.cpp src/world/world.cpp
)
target_include_directories(swbridge PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_compile_definitions(swbridge PUBLIC UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
target_link_libraries(swbridge PUBLIC ole32 windowscodecs)

# The skeleton of a mod (SW_MOD, sw_mod_start / sw_mod_stop, log, sleep, rt()).
add_library(swmodkit STATIC src/core/mod.cpp)
target_link_libraries(swmodkit PUBLIC swbridge)

function(sw_add_mod name)
    add_library(${name} SHARED ${ARGN})
    target_link_libraries(${name} PRIVATE swmodkit)
    set_target_properties(${name} PROPERTIES PREFIX "" OUTPUT_NAME "${name}")
    if(MSVC)
        target_compile_options(${name} PRIVATE /W4 /permissive- /utf-8)
        set_property(TARGET ${name} PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded")
    endif()
endfunction()

if(MSVC)
    foreach(target swbridge swmodkit)
        target_compile_options(${target} PRIVATE /W4 /permissive- /utf-8)
        set_property(TARGET ${target} PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded")
    endforeach()
endif()

# Your mod: sw_add_mod(my_mod path/to/mod.cpp [more_sources.cpp ...])
# The examples (each in examples/<name>/):
sw_add_mod(delta_example examples/example_mod/mod.cpp)        # the smallest mod
sw_add_mod(shader_config examples/shader_config/mod.cpp)      # #define macros, GLSL 460, shaders rebuilt while the game runs, post-processing (presets.hpp)
sw_add_mod(cloud_control examples/cloud_control/mod.cpp)      # where the clouds appear

# No-game tests of the SDK services (status, settings, tasks, services, peer messages, UI toolkit, diagnostics).
enable_testing()
add_library(sdk_testmod SHARED tests/sdk_testmod.cpp)
target_link_libraries(sdk_testmod PRIVATE swbridge)
add_executable(swsdk_test tests/sdk_test.cpp)
target_link_libraries(swsdk_test PRIVATE swbridge)
add_dependencies(swsdk_test sdk_testmod)
foreach(t sdk_testmod swsdk_test)
    set_property(TARGET ${t} PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded")
endforeach()
add_test(NAME sdk COMMAND swsdk_test $<TARGET_FILE:sdk_testmod>)
