# Two engine targets:
#   engine           - headless-safe systems (core, input state, CPU mesh /
#                      camera math; later: scene, physics, networking). The
#                      dedicated server links ONLY this; it must never depend
#                      on SDL/GL/audio.
#   engine_platform  - window/GL/input-device layer (SDL3 + glad + ImGui);
#                      rendering and debug UI. Client-only.

add_library(engine STATIC
    animation/ragdoll_rig.cpp
    animation/ragdoll_rig.h
    animation/skeleton.cpp
    animation/skeleton.h
    assets/asset_cache.cpp
    assets/asset_cache.h
    assets/gltf_loader.cpp
    assets/gltf_loader.h
    assets/paths.cpp
    assets/paths.h
    assets/surface.h
    core/assert.h
    core/secure_random.h
    core/sha1.cpp
    core/sha1.h
    core/log.cpp
    core/log.h
    core/time.cpp
    core/time.h
    core/version.cpp
    core/version.h
    net/byte_buffer.cpp
    net/byte_buffer.h
    net/client_transport.h
    net/composite_transport.cpp
    net/composite_transport.h
    net/loopback.cpp
    net/loopback.h
    net/transport.cpp
    net/transport.h
    net/websocket_handshake.h
    net/websocket_host.cpp
    net/websocket_host.h
    net/websocket_parser.cpp
    net/websocket_parser.h
    physics/character_controller.cpp
    physics/character_controller.h
    physics/physics_internal.h
    physics/physics_world.cpp
    physics/physics_world.h
    physics/ragdoll.cpp
    platform/input.cpp
    platform/input.h
    rendering/camera.cpp
    rendering/camera.h
    rendering/decal_pool.cpp
    rendering/decal_pool.h
    rendering/environment.cpp
    rendering/environment.h
    rendering/light.cpp
    rendering/light.h
    rendering/mesh_data.cpp
    rendering/mesh_data.h
    rendering/particle_sim.cpp
    rendering/particle_sim.h
    rendering/postfx_math.cpp
    rendering/postfx_math.h
    scene/scene.cpp
    scene/scene.h
    scene/transform.cpp
    scene/transform.h
)
add_library(fps::engine ALIAS engine)

# Engine headers are included as "engine/core/log.h" etc., so the include
# root is the repository root.
target_include_directories(engine PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}/..")

target_link_libraries(engine
    PUBLIC glm::glm
    PRIVATE cgltf stb Jolt enet fps_json
)
if(WIN32)
    # WebSocketHost uses Winsock directly.
    target_link_libraries(engine PRIVATE ws2_32)
endif()

# Keep the version on the single translation unit that consumes it.
set(FPS_RELEASE_VERSION "" CACHE STRING "Explicit release tag for a packaged build")
set(fps_version "${PROJECT_VERSION}")
if(FPS_RELEASE_VERSION)
    if(NOT FPS_RELEASE_VERSION MATCHES "^v[0-9]+[.][0-9]+[.][0-9]+(-[a-zA-Z0-9.-]+)?$")
        message(FATAL_ERROR "Invalid FPS_RELEASE_VERSION tag")
    endif()
    set(fps_version "${FPS_RELEASE_VERSION}")
elseif(NOT EMSCRIPTEN)
    find_package(Git QUIET)
    if(GIT_FOUND AND EXISTS "${PROJECT_SOURCE_DIR}/.git")
        execute_process(
            COMMAND "${GIT_EXECUTABLE}" describe --tags --match "v[0-9]*" --always --abbrev=8
            WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}" OUTPUT_VARIABLE fps_revision
            OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
        if(fps_revision MATCHES "^v[0-9]+[.][0-9]+[.][0-9]+[a-zA-Z0-9.-]*$")
            set(fps_version "${fps_revision}")
        elseif(fps_revision MATCHES "^[0-9a-f]+$")
            set(fps_version "${PROJECT_VERSION}+${fps_revision}")
        endif()
    endif()
endif()
set_property(SOURCE core/version.cpp APPEND PROPERTY COMPILE_DEFINITIONS ENG_VERSION_STRING="${fps_version}")
file(WRITE "${PROJECT_BINARY_DIR}/fps-version.txt" "${fps_version}\n")

target_compile_definitions(engine
    # Assertions are enabled for Debug builds of the engine AND all consumers.
    PUBLIC $<$<CONFIG:Debug>:ENG_ENABLE_ASSERTS>
)

if(FPS_ENABLE_WEBRTC)
    target_sources(engine PRIVATE net/webrtc_host.cpp net/webrtc_host.h)
    target_link_libraries(engine PRIVATE LibDataChannel::LibDataChannelStatic)
    target_compile_definitions(engine PUBLIC FPS_HAS_WEBRTC)
endif()

# The BROWSER half of WebRTC is not gated on FPS_ENABLE_WEBRTC, and needs no
# libdatachannel: a browser already has an RTCPeerConnection, so this is
# hand-written JS behind a C boundary. Gating it would mean the web client
# could only speak WebRTC in a configuration that fetches a large native
# dependency it never links.
if(EMSCRIPTEN)
    target_sources(engine PRIVATE net/webrtc_client.cpp net/webrtc_client.h)
endif()

# Keep TLS out of the dedicated server, even when both apps are built.
if(FPS_BUILD_CLIENT AND NOT EMSCRIPTEN)
    add_library(desktop_transport STATIC
        net/client_transport.cpp net/native_websocket.cpp net/native_websocket.h)
    target_link_libraries(desktop_transport PUBLIC fps::engine PRIVATE CURL::libcurl_static)
    target_compile_definitions(desktop_transport PRIVATE FPS_NATIVE_WEBSOCKET)
    if(WIN32)
        target_link_libraries(desktop_transport PRIVATE bcrypt)
    endif()
    fps_set_warnings(desktop_transport)
    fps_enable_sanitizers(desktop_transport)
else()
    target_sources(engine PRIVATE net/client_transport.cpp)
endif()

fps_set_warnings(engine)
fps_enable_sanitizers(engine)

# Client-only. A dedicated-server build (FPS_BUILD_CLIENT=OFF) never defines
# this target, and none of its dependencies are even fetched -- see the note in
# third_party/CMakeLists.txt.
if(NOT FPS_BUILD_CLIENT)
    return()
endif()

add_library(engine_platform STATIC
    audio/audio_engine.cpp
    audio/audio_engine.h
    audio/mix.h
    audio/audio_listener.h
    audio/occlusion.h
    audio/microphone.cpp
    audio/microphone.h
    debug/imgui_layer.cpp
    debug/imgui_layer.h
    platform/window.cpp
    platform/window.h
    rendering/debug_draw.cpp
    rendering/debug_draw.h
    rendering/decal_renderer.cpp
    rendering/decal_renderer.h
    rendering/gl_util.cpp
    rendering/gl_util.h
    rendering/gpu_mesh.cpp
    rendering/gpu_mesh.h
    rendering/joint_texture.cpp
    rendering/joint_texture.h
    rendering/particle_renderer.cpp
    rendering/particle_renderer.h
    rendering/postfx.cpp
    rendering/postfx.h
    rendering/render_target.cpp
    rendering/render_target.h
    rendering/screenshot.cpp
    rendering/screenshot.h
    rendering/shader.cpp
    rendering/shader.h
    rendering/shadow_map.cpp
    rendering/shadow_map.h
    rendering/sky.cpp
    rendering/sky.h
    rendering/texture.cpp
    rendering/texture.h
)
add_library(fps::engine_platform ALIAS engine_platform)

target_link_libraries(engine_platform
    PUBLIC fps::engine imgui
    PRIVATE SDL3::SDL3 miniaudio stb
)
if(NOT EMSCRIPTEN)
    # glad loads desktop GL entry points; WebGL functions come from the
    # browser, so the loader is native-only.
    target_link_libraries(engine_platform PUBLIC glad)
endif()

fps_set_warnings(engine_platform)
fps_enable_sanitizers(engine_platform)
