cmake_minimum_required(VERSION 3.20)
project(DeltaLoaderModSDK LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

add_library(swbridge STATIC
    src/signature.cpp src/sha256.cpp src/pe_file.cpp src/process.cpp
    src/runtime.cpp src/hook.cpp src/console.cpp src/instances.cpp
    src/registry.cpp src/settings.cpp src/events.cpp src/api.cpp src/ui.cpp
    src/game.cpp src/world.cpp src/tiles.cpp src/start_tiles.cpp
    src/textures.cpp src/mesh.cpp src/camera.cpp src/physics.cpp
    src/mapicons.cpp src/render.cpp src/network.cpp src/overlay.cpp src/vfs.cpp
    src/audio.cpp src/game_state.cpp src/input.cpp src/weather.cpp
    src/vehicle.cpp src/flags.cpp src/trees.cpp src/discord.cpp src/image_load.cpp
    src/shader_build.cpp src/clouds.cpp src/postfx.cpp
    src/panel.cpp src/lights.cpp src/mod_status.cpp src/services.cpp src/mod_store.cpp src/tasks.cpp src/peer.cpp
    src/ui_kit.cpp src/diagnostics.cpp
)
target_include_directories(swbridge PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/include)
target_compile_definitions(swbridge PUBLIC UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
target_link_libraries(swbridge PUBLIC ole32 windowscodecs)

add_library(swmodkit STATIC src/mod.cpp)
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

# Add each mod as: sw_add_mod(my_mod path/to/mod.cpp [more_sources.cpp ...])
sw_add_mod(delta_example src/example_mod.cpp)
# Ready-made mods with an ini file of their own (see the head of each file)
sw_add_mod(shader_config src/shader_config_mod.cpp)   # your own #define macros, GLSL 460, shaders rebuilt while the game runs, post-processing effects
sw_add_mod(cloud_control src/cloud_control_mod.cpp)   # where the clouds appear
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
