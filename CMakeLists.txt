cmake_minimum_required(VERSION 3.25)

project(fps
    VERSION 0.1.0
    DESCRIPTION "A small custom C++ game engine and an online FPS built on it"
    LANGUAGES C CXX)  # C is needed for vendored C libraries (glad, later ENet)

# Detect whether we are the top-level project (affects defaults only).
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    set(FPS_IS_TOP_LEVEL ON)
else()
    set(FPS_IS_TOP_LEVEL OFF)
endif()

option(FPS_BUILD_FUZZERS "Build in-process parser tests with Clang libFuzzer" OFF)
if(FPS_BUILD_FUZZERS)
    if(NOT CMAKE_CXX_COMPILER_ID MATCHES "^(Apple)?Clang$" OR MSVC OR EMSCRIPTEN)
        message(FATAL_ERROR "FPS_BUILD_FUZZERS requires a native Clang toolchain with libFuzzer")
    endif()
    set(FPS_ENABLE_SANITIZERS ON)
endif()

option(FPS_BUILD_TESTS "Build unit tests" ${FPS_IS_TOP_LEVEL})
option(FPS_ENABLE_SANITIZERS "Enable Address + UB sanitizers (non-MSVC)" OFF)
option(FPS_WARNINGS_AS_ERRORS "Treat compiler warnings as errors" OFF)
# WebRTC is opt-in. libdatachannel pulls in five submodules and needs a TLS
# backend, and Windows runners have no system OpenSSL -- so enabling it by
# default would break the three-platform CI for a transport most builds do
# not need. Browsers still work over the WebSocket transport without it.
option(FPS_ENABLE_WEBRTC "Build the WebRTC DataChannel transport (needs a TLS backend)" OFF)
# A dedicated server needs none of the client's window/GL/audio stack, and on a
# headless host it cannot even CONFIGURE it: SDL3's CMake hard-errors when no
# X11 or Wayland development libraries are present, whether or not the target
# is ever built. Turning this off skips SDL3, ImGui, glad and miniaudio
# entirely -- no fetch, no configure, no graphics packages needed. This is what
# docs/deploy.md builds with.
option(FPS_PACKAGE_CLIENT "Build the desktop app with its platform icon and launcher" OFF)
option(FPS_BUILD_CLIENT "Build the graphical client (needs SDL/GL/audio)" ON)
if(EMSCRIPTEN AND NOT FPS_BUILD_CLIENT)
    # The browser target IS the client; there is no server to build here.
    message(FATAL_ERROR "FPS_BUILD_CLIENT=OFF makes no sense for an Emscripten build")
endif()

set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON) # consumed by clang-tidy and IDEs

# Single-config generators default to Debug so a fresh checkout "just works".
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Debug CACHE STRING "Build type" FORCE)
    set_property(CACHE CMAKE_BUILD_TYPE PROPERTY STRINGS Debug Release RelWithDebInfo)
endif()

list(APPEND CMAKE_MODULE_PATH "${CMAKE_CURRENT_SOURCE_DIR}/cmake")
include(CompilerWarnings)
include(Sanitizers)

add_subdirectory(third_party)
if(FPS_BUILD_FUZZERS)
    # Leave third-party sources alone. Instrument the parsers themselves,
    # even when they live in a static archive linked to a short driver.
    add_compile_options($<$<COMPILE_LANGUAGE:CXX>:-fsanitize=fuzzer-no-link>)
    add_link_options(-fsanitize=fuzzer-no-link)
endif()
add_subdirectory(engine)
add_subdirectory(game)

if(FPS_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()

if(FPS_BUILD_FUZZERS)
    add_subdirectory(tests/fuzz)
endif()
