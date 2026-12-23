// CMakeLists.txt — builds the INTERNAL shared library (libhvh.so).
//
// The Rust external is a separate Cargo workspace (Cargo.toml at this dir's
// root); do not mix the two. Build the external with `cargo build --release`
// from the repo root, and the internal with the commands below.
//
//   cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
//   cmake --build build --parallel
//
// Output: build/libhvh.so  +  build/hvh-inject
//
// Layout (recursive glob):
//   internal/src/core/*.cpp     logger, offsets, bridge, config, settings
//   internal/src/features/*.cpp ragebot, antiaim, resolver, exploits, esp,
//                               triggerbot, rcs, movement, no_flash
//   internal/src/menu/*.cpp     menu.cpp + style.cpp
//   third_party/               vendored imgui (+ SDL3 backend), funchook,
//                              distorm, and any other .c/.cpp sources

cmake_minimum_required(VERSION 3.24)
project(hvh CXX C)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)

# Default to Release unless overridden.
if (CMAKE_BUILD_TYPE STREQUAL "")
    set(CMAKE_BUILD_TYPE Release)
endif()

# Output the .so and the injector into ${CMAKE_SOURCE_DIR}/build/.
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY ${CMAKE_SOURCE_DIR}/build)
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY ${CMAKE_SOURCE_DIR}/build)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_SOURCE_DIR}/build)

# --- external deps -------------------------------------------------------

# Vulkan is required: we hook the present path on a fake device and render
# the overlay inside the game's swapchain (in-process Vulkan overlay beats
# any layer-shell/X11 window on Hyprland — see README).
find_package(Vulkan REQUIRED)

# SDL3 is the input backend for the menu (imgui_sdl3.cpp).
find_package(SDL3 REQUIRED)

# --- collect sources -----------------------------------------------------
# Recursive glob of internal/src/**/*.cpp + any .c in third_party/.
# NOTE: CMake only re-globs when cmake is re-run. If you add a new .cpp
# under internal/src/ without touching this file, re-run:
#   cmake -S . -B build
# before building, or the new file will not be compiled into libhvh.so.
file(GLOB_RECURSE HVH_INTERNAL_SOURCES
    ${CMAKE_CURRENT_SOURCE_DIR}/internal/src/*.cpp)

# Vendored third-party sources (imgui + backends, funchook, distorm, ...).
# Each vendored project ships its own .c/.cpp files; we compile them all in.
# distorm is C; funchook is C; imgui is C++. GLOB both .c and .cpp.
file(GLOB_RECURSE THIRD_PARTY_SOURCES
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party/*.cpp
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party/*.c)

# The injector is a separate native executable, not part of the .so.
add_executable(hvh-inject tools/hvh-inject.c)
set_target_properties(hvh-inject PROPERTIES C_STANDARD 11)

# --- main target ---------------------------------------------------------

add_library(hvh SHARED
    ${HVH_INTERNAL_SOURCES}
    ${THIRD_PARTY_SOURCES}
)

# The vendored headers live in per-project include/ or alongside the .c
# files; add every directory that contains a header so `#include <funchook.h>`
# and `#include <distorm.h>` resolve without absolute paths.
target_include_directories(hvh PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/internal/include
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party/imgui
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party/funchook/include
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party/funchook
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party/distorm/include
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party/distorm/src
)

# Release flags: -O2 -fPIC -fvisibility=hidden -Wl,--gc-sections.
# fvisibility=hidden keeps the export table small (only the hook entry +
# any C-ABI symbols we deliberately mark default) — matters on HvH because
# a small export surface is a smaller scan target.
target_compile_options(hvh PRIVATE
    -O2
    -fno-exceptions
    -fno-rtti
    -fvisibility=hidden
    -fvisibility-inlines-hidden
    -Wall
    -Wno-unused-parameter
)

# Linker flags live on the link line; in compile options -Wl,* is dropped
# by gcc when not linking, so --gc-sections never reached ld.
target_link_options(hvh PRIVATE -Wl,--gc-sections)

# Link the vulkan loader, SDL3, dl, pthread, and the vendored funchook.
target_link_libraries(hvh PRIVATE
    Vulkan::Vulkan
    SDL3::SDL3
    ${CMAKE_DL_LIBS}
    pthread
)

# The injector doesn't need SDL3/Vulkan; just dl.
target_link_libraries(hvh-inject PRIVATE ${CMAKE_DL_LIBS} pthread)
target_compile_options(hvh-inject PRIVATE -O2 -fvisibility=hidden)

# --- menu-preview target -------------------------------------------------
# Standalone SDL3+Vulkan window that renders the real menu.cpp + style.cpp
# so you can see the UI without the game. Links the two menu translation
# units against stubbed settings()/read_bridge()/antiaim/config/logger
# symbols (tools/preview/preview_stub.cpp).
#
# Usage (on any box with a Vulkan driver + SDL3):
#   cmake --build build --target menu-preview
#   ./build/menu-preview
#
# INSERT toggles the menu; F9 panic-off; B anti-aim.

add_executable(menu-preview
    tools/preview/preview.cpp
    tools/preview/preview_stub.cpp
    internal/src/menu/menu.cpp
    internal/src/menu/style.cpp
    internal/src/menu/widgets.cpp
    third_party/imgui/imgui.cpp
    third_party/imgui/imgui_draw.cpp
    third_party/imgui/imgui_tables.cpp
    third_party/imgui/imgui_widgets.cpp
    third_party/imgui/imgui_impl_sdl3.cpp
    third_party/imgui/imgui_impl_vulkan.cpp
)

target_include_directories(menu-preview PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/internal/include
    ${CMAKE_CURRENT_SOURCE_DIR}/third_party/imgui
)

target_compile_options(menu-preview PRIVATE
    -O2
    -Wall
    -Wno-unused-parameter
)

target_link_libraries(menu-preview PRIVATE
    Vulkan::Vulkan
    SDL3::SDL3
    m
)

add_custom_target(menu-preview-run
    COMMAND menu-preview
    DEPENDS menu-preview
    USES_TERMINAL
)

# --- convenience alias so users can `cmake --build . --target hvh-lib` -
add_custom_target(hvh-lib DEPENDS hvh)
