# Simulation code shared verbatim by client (prediction) and server
# (authority). Headless-safe: links engine core only, never SDL/GL.
add_library(game_shared STATIC
    shared/aim_review.cpp
    shared/aim_review.h
    shared/box_geometry.cpp
    shared/map_share.cpp
    shared/map_share.h
    shared/box_map.cpp
    shared/box_map.h
    shared/breakables.cpp
    shared/breakables.h
    shared/break_collision.h
    shared/door_collision.h
    shared/break_damage.cpp
    shared/break_damage.h
    shared/bot.cpp
    shared/bot.h
    shared/bot_tactics.h
    shared/footsteps.cpp
    shared/footsteps.h
    shared/traversal.cpp
    shared/traversal.h
    shared/lift_motion.cpp
    shared/lift_motion.h
    shared/survival.cpp
    shared/survival.h
    shared/zombie_economy.cpp
    shared/zombie_economy.h
    shared/zombies.cpp
    shared/zombies.h
    shared/surf_ghost.cpp
    shared/surf_ghost.h
    shared/surf_run.cpp
    shared/surf_run.h
    shared/surface.cpp
    shared/surface.h
    shared/health.h
    shared/highlight.cpp
    shared/highlight.h
    shared/hitscan.h
    shared/grenade.cpp
    shared/grenade.h
    shared/input_command.h
    shared/input_queue.h
    shared/interaction.h
    shared/interpolation.cpp
    shared/interpolation.h
    shared/map_chunks.cpp
    shared/map_chunks.h
    shared/map_geometry.cpp
    shared/map_geometry.h
    shared/map_markers.cpp
    shared/map_markers.h
    shared/match_flow.cpp
    shared/match_flow.h
    shared/nav.cpp
    shared/nav.h
    shared/objectives.cpp
    shared/objectives.h
    shared/party.h
    shared/penetration.cpp
    shared/ping.cpp
    shared/ping.h
    shared/ping_budget.h
    shared/penetration.h
    shared/attachments.h
    shared/player_class.h
    shared/player_color.h
    shared/player_movement.cpp
    shared/player_movement.h
    shared/prediction.cpp
    shared/prediction.h
    shared/challenges.cpp
    shared/challenges.h
    shared/challenge_catalog.inc
    shared/profile.cpp
    shared/profile.h
    shared/cosmetics.h
    shared/secure_random.h
    shared/house_rules.cpp
    shared/decode_message.cpp
    shared/protocol.cpp
    shared/protocol.h
    shared/rating.cpp
    shared/rating.h
    shared/replay.cpp
    shared/replay.h
    shared/rocket.h
    shared/snapshot_history.h
    shared/shot_prediction.cpp
    shared/shot_prediction.h
    shared/visibility.cpp
    shared/visibility.h
    shared/weapon.cpp
    shared/weapon.h
)
add_library(fps::game_shared ALIAS game_shared)
target_link_libraries(game_shared PUBLIC fps::engine PRIVATE fps_json)
fps_set_warnings(game_shared)
fps_enable_sanitizers(game_shared)

# The client and the dedicated executable run the same authoritative
# game. Only the dedicated executable opens network listeners.
add_library(game_server STATIC
    server/server_competition.cpp
    server/room_competition.cpp
    server/server_aim.cpp
    server/server_balance.cpp
    server/server_game.cpp
    server/spectator_stream.cpp
    server/spectator_stream.h
    server/match_replay.cpp
    server/match_replay.h
    server/server_recording.cpp
    server/replay_archive.cpp
    server/replay_archive.h
    server/server_survival.cpp
    server/server_zombie_attacks.cpp
    server/server_zombie_economy.cpp
    server/server_zombies.cpp
    server/server_modes.cpp
    server/server_objectives.cpp
    server/server_search.cpp
    server/server_duel.cpp
    server/server_party.cpp
    server/server_spawns.cpp
    server/server_pickups.cpp
    server/server_streaks.cpp
    server/server_bots.cpp
    server/server_pings.cpp
    server/server_challenges.cpp
    server/server_cosmetics.cpp
    server/server_profiles.cpp
    server/server_ratings.cpp
    server/server_rockets.cpp
    server/server_game.h
    # Deliberately NOT gated on FPS_ENABLE_WEBRTC: the router talks to a
    # narrow SignallingHost interface, not to libdatachannel, so it builds
    # and is tested in the default configuration -- which is the one CI
    # runs and therefore the only one whose tests are ever green.
    server/signalling_router.cpp
    server/signalling_router.h
    server/stats_store.cpp
    server/stats_store.h
    server/word_filter.cpp
    server/status.cpp
    server/status.h
)
if(NOT EMSCRIPTEN)
    target_sources(game_server PRIVATE
        server/balance_archive.cpp server/balance_archive.h
        server/room_router.cpp server/room_router.h
        server/moderation.cpp
        server/report_store.cpp
        server/map_library.cpp
        server/map_library.h
        server/report_store.h server/moderation.h
        server/vote_kick.cpp server/vote_kick.h
        server/room_admin.cpp
        server/room_reports.cpp
        server/room_library.cpp)
    if(WIN32)
        target_link_libraries(game_server PRIVATE bcrypt)
    endif()
endif()
add_library(fps::game_server ALIAS game_server)
# PUBLIC: ServerGame's headers expose engine and shared-game types, so
# anything linking game_server needs both anyway -- and must NOT name
# them again itself, or each archive lands on the link line twice.
target_link_libraries(game_server PUBLIC fps::engine fps::game_shared)
fps_set_warnings(game_server)
fps_enable_sanitizers(game_server)

# Client rules tested headlessly. Keep platform backends out of this target.
if(FPS_BUILD_CLIENT OR FPS_BUILD_TESTS OR FPS_BUILD_FUZZERS)
    add_library(game_client_core STATIC
        client/spectator_view.cpp
        client/spectator_view.h
        client/theater_controls.cpp
        client/theater_controls.h
        client/gamepad.cpp
        client/gamepad.h
        client/scoreboard.h
        client/rocket_view.h
        client/sound_cues.h
        client/footfall_audio.h
        client/minimap_plan.cpp
        client/minimap_plan.h
        client/minimap_contacts.cpp
        client/minimap_contacts.h
        client/ping.cpp
        client/ping.h
        client/mode_display.h
        client/moving_scenery.cpp
        client/moving_scenery.h
        client/weapon_controls.h
        client/hud_bindings.h
        client/hud_layout.h
        client/hud_settings.h
        client/hud_colours.h
        client/snapshot_loss.h
        client/control_preferences.h
        client/announcer.cpp
        client/announcer.h
        client/surf_records.cpp
        client/surf_records.h
        client/settings.cpp
        client/settings.h
        client/server_address.cpp
        client/server_address.h
        client/stick.h
        client/tutorial.cpp
        client/tutorial.h
        client/challenge_feed.h
        client/results.h
        client/results_actions.h
        client/highlight_timeline.h
        client/cosmetic_picker.h
        client/moderation_state.cpp
        client/moderation_state.h
        client/library_state.cpp
        client/library_state.h
        client/challenge_feed.cpp
        client/character_animation.cpp
        client/character_animation.h
        client/touch.cpp
        client/touch.h
        client/voice_jitter.cpp
        client/voice_jitter.h
    )
    add_library(fps::game_client_core ALIAS game_client_core)
    if(NOT EMSCRIPTEN AND FPS_WEB_SERVER_URL MATCHES "^wss://")
        target_compile_definitions(game_client_core PRIVATE FPS_WEB_SERVER_URL="${FPS_WEB_SERVER_URL}")
    endif()
    target_link_libraries(game_client_core PUBLIC fps::game_shared PRIVATE fps_json)
    if(WIN32)
        target_link_libraries(game_client_core PRIVATE bcrypt)
    endif()
    fps_set_warnings(game_client_core)
    fps_enable_sanitizers(game_client_core)
endif()

# The graphical client. Skipped for a dedicated-server build, which does not
# have engine_platform at all (see engine/CMakeLists.txt).
if(FPS_BUILD_CLIENT OR FPS_BUILD_FUZZERS)
add_library(game_voice_codec STATIC client/voice_codec.cpp client/voice_codec.h)
target_link_libraries(game_voice_codec PRIVATE fps::game_shared opus)
fps_set_warnings(game_voice_codec)
fps_enable_sanitizers(game_voice_codec)
endif()

if(FPS_BUILD_CLIENT)

add_executable(fps_client
    client/attachment_models.cpp
    client/attachment_models.h
    client/weapon_preview.cpp
    client/weapon_preview.h
    client/box_scene.h
    client/break_effects.cpp
    client/break_effects.h
    client/minimap_hud.cpp
    client/minimap_hud.h
    client/minimap_view.cpp
    client/minimap_view.h
    client/map_history.h
    client/spectator_hud.h
    client/theater_hud.h
    client/replay_session.cpp
    client/replay_session.h
    client/theater.cpp
    client/theater.h
    client/map_editor.cpp
    client/map_editor.h
    client/main.cpp
    client/client_mode.h
    client/surf_ghost_renderer.cpp
    client/surf_ghost_renderer.h
    client/surf_practice.h
    client/surf_practice.cpp
    client/combat_effects.cpp
    client/combat_effects.h
    client/debug_hud.cpp
    client/debug_hud.h
    client/frame_hud.cpp
    client/frame_hud.h
    client/match_events.cpp
    client/match_events.h
    client/session_events.cpp
    client/session_events.h
    client/snapshot_reconciliation.cpp
    client/snapshot_reconciliation.h
    client/viewmodel.cpp
    client/viewmodel.h
    client/character_mesh.h
    client/character_mesh.cpp
    client/zombie_renderer.cpp
    client/client_args.cpp
    client/client_args.h
    client/local_match.cpp
    client/local_match.h
    client/map_renderer.cpp
    client/map_renderer.h
    client/controller_view.h
    client/settings_store.cpp
    client/settings_store.h
    client/highlight_playback.cpp
    client/highlight_playback.h
    client/impact_decals.cpp
    client/impact_decals.h
    client/tutorial_hud.cpp
    client/tutorial_hud.h
    client/tutorial_capture.h
    client/tutorial_range.h
    client/challenge_ui.cpp
    client/cosmetic_ui.cpp
    client/moderation_ui.cpp
    client/moderation_ui.h
    client/library_ui.cpp
    client/library_ui.h
    client/menu_panel.h
    client/cosmetic_ui.h
    client/cosmetic_art.cpp
    client/cosmetic_art.h
    client/cosmetic_art.inc
    client/challenge_ui.h
    client/match_hud.cpp
    client/match_hud.h
    client/shadow_filter.h
    client/surface_lighting.h
    client/survival_hud.h
    client/hud_display.h
    client/damage_cues.h
    client/damage_cues.cpp
    client/interaction_hud.cpp
    client/interaction_hud.h
    client/frame_study.h
    client/map_draws.h
    client/results_controls.h
    client/pickup_prompt.h
    client/search_prompts.h
    client/lobby_panel.cpp
    client/lobby_panel.h
    client/lobby_plans.h
    client/match_panels.cpp
    client/match_panels.h
    client/practice_range.h
    client/class_ui.cpp
    client/class_screen.cpp
    client/class_screen.h
    client/sound_cues.cpp
    client/ping_hud.cpp
    client/ping_hud.h
    client/traversal_effects.h
    client/traversal_effects.cpp
    client/class_ui.h
    client/objective_models.h
    client/profile_ui.cpp
    client/profile_ui.h
    client/match_audio.cpp
    client/match_audio.h
    client/menu.cpp
    client/menu.h
    client/touch_hud.h
    client/ui.cpp
    client/ui.h
    client/net_client.cpp
    client/net_client.h
    client/voice_chat.cpp
    client/voice_chat.h
    client/ragdolls.cpp
    client/ragdolls.h
    # Browser-only, and guarded by #if __EMSCRIPTEN__ so a native build
    # compiles it away to nothing rather than needing a second source list.
    client/web_maps.cpp
    client/web_maps.h
    client/rtc_transport.cpp
    client/rtc_transport.h
)
target_link_libraries(fps_client PRIVATE fps::engine_platform fps::game_client_core
    fps::game_server stb game_voice_codec)
if(NOT EMSCRIPTEN)
    target_sources(game_client_core PRIVATE client/user_data.cpp client/user_data.h)
    target_link_libraries(fps_client PRIVATE desktop_transport)
    # engine_platform already links SDL. The native preference store also
    # needs SDL's headers, without another copy of its archive.
    target_include_directories(fps_client SYSTEM PRIVATE
        "$<TARGET_PROPERTY:SDL3::SDL3,INTERFACE_INCLUDE_DIRECTORIES>")
    if(FPS_PACKAGE_CLIENT AND APPLE)
        set(bundle_version "${PROJECT_VERSION}")
        if(FPS_RELEASE_VERSION MATCHES "^v([0-9]+[.][0-9]+[.][0-9]+)")
            set(bundle_version "${CMAKE_MATCH_1}")
        endif()
        set(icon "${CMAKE_CURRENT_SOURCE_DIR}/desktop/FPS.icns")
        target_sources(fps_client PRIVATE "${icon}")
        set_source_files_properties("${icon}" PROPERTIES MACOSX_PACKAGE_LOCATION Resources)
        set_target_properties(fps_client PROPERTIES
            OUTPUT_NAME FPS
            MACOSX_BUNDLE TRUE
            MACOSX_BUNDLE_BUNDLE_NAME FPS
            MACOSX_BUNDLE_GUI_IDENTIFIER "ca.yanzhenchen.fps"
            MACOSX_BUNDLE_BUNDLE_VERSION "${bundle_version}"
            MACOSX_BUNDLE_SHORT_VERSION_STRING "${bundle_version}"
            MACOSX_BUNDLE_ICON_FILE FPS.icns)
    elseif(FPS_PACKAGE_CLIENT AND WIN32)
        enable_language(RC)
        target_sources(fps_client PRIVATE desktop/icon.rc)
        target_include_directories(fps_client PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}/desktop")
        set_target_properties(fps_client PROPERTIES WIN32_EXECUTABLE TRUE)
        if(MSVC)
            # Match the runtime code page to UTF-8 paths used by asset libraries.
            target_sources(fps_client PRIVATE desktop/utf8.manifest)
            # Use the CRT's normal argv and retain redirected stdout for --version.
            target_link_options(fps_client PRIVATE /ENTRY:mainCRTStartup)
        endif()
    endif()
endif()
fps_set_warnings(fps_client)
fps_enable_sanitizers(fps_client)
if(FPS_CLIENT_URL AND NOT EMSCRIPTEN)
    target_compile_definitions(fps_client PRIVATE FPS_CLIENT_URL="${FPS_CLIENT_URL}")
endif()

if(EMSCRIPTEN)
    # The landing page can fetch before wasm starts. Derive its endpoint
    # from the same deployment URL as the client, dropping any WS path.
    set(FPS_STATUS_ORIGIN "http://localhost:7778")
    if(FPS_WEB_SERVER_URL MATCHES "^ws(s?)://([^/?#]+)")
        set(FPS_STATUS_ORIGIN "http${CMAKE_MATCH_1}://${CMAKE_MATCH_2}")
        string(REPLACE "&" "&amp;" FPS_STATUS_ORIGIN "${FPS_STATUS_ORIGIN}")
        string(REPLACE "\"" "&quot;" FPS_STATUS_ORIGIN "${FPS_STATUS_ORIGIN}")
        string(REPLACE "<" "&lt;" FPS_STATUS_ORIGIN "${FPS_STATUS_ORIGIN}")
    endif()
    set(fps_shell "${CMAKE_CURRENT_BINARY_DIR}/CMakeFiles/shell.html")
    configure_file("${CMAKE_SOURCE_DIR}/web/shell.html" "${fps_shell}" @ONLY)
    # WebAssembly client: WebGL2 (GLES3), grow memory, exceptions (Jolt),
    # and bake common assets into the virtual filesystem at /assets
    # (find_assets_root() locates it from the MEMFS root cwd).
    # Note: file-path options are separate list items (not "SHELL:-x path")
    # so CMake quotes paths that contain spaces; the repo path may have them.
    target_link_options(fps_client PRIVATE
        "SHELL:-s MAX_WEBGL_VERSION=2"
        "SHELL:-s MIN_WEBGL_VERSION=2"
        "SHELL:-s FULL_ES3=1"
        "SHELL:-s ALLOW_MEMORY_GROWTH=1"
        "SHELL:-s INITIAL_MEMORY=134217728"
        "SHELL:-s STACK_SIZE=4MB"
        "SHELL:-s EXIT_RUNTIME=0"
        "SHELL:-s DISABLE_EXCEPTION_CATCHING=0"
        # miniaudio's JS glue reaches for `Module.HEAPF32.buffer` in its audio
        # callback. Emscripten stopped putting the heap views on Module by
        # default, so that read throws -- every callback, uncaught, inside the
        # audio device. Verified in the browser: before this flag
        # `Module.HEAPF32` is undefined and the console fills with
        # "Cannot read properties of undefined (reading 'buffer')"; after it,
        # the view is there and the errors stop.
        #
        # It shipped: the client live on Vercel has the same call, so the web
        # build has had no working audio.
        #
        # The browser smoke test did NOT miss this by ignoring the console --
        # it already fails on any uncaught page exception. It missed it
        # because headless Chrome has no audio output device and no user
        # gesture, so miniaudio's callback never runs there and never throws.
        # Catching this in CI means giving that browser an audio device
        # (--use-fake-device-for-media-stream and friends), not teaching the
        # test to listen.
        "SHELL:-s EXPORTED_RUNTIME_METHODS=HEAPF32"
        "SHELL:-l websocket.js"
        --preload-file "${CMAKE_SOURCE_DIR}/assets@/assets"
        # Arena GLBs are independent packages. Their original source
        # textures are already embedded in the GLBs. Keep both decal atlases.
        --exclude-file "*/maps/*"
        "SHELL:--exclude-file '*/textures/[!d]*.png'"
        --shell-file "${fps_shell}"
    )
    target_compile_options(fps_client PRIVATE -fexceptions)
    # Deployed builds bake in their server URL (docs/deploy.md):
    #   emcmake cmake --preset web -DFPS_WEB_SERVER_URL=wss://fps.example.com
    if(FPS_WEB_SERVER_URL)
        target_compile_definitions(fps_client PRIVATE FPS_WEB_SERVER_URL="${FPS_WEB_SERVER_URL}")
    endif()
    # Emit fps_client.html (+ .js, .wasm, .data).
    set_target_properties(fps_client PROPERTIES SUFFIX ".html")
    # Changes to the shell and preloaded UI assets also require a relink.
    file(GLOB weapon_files CONFIGURE_DEPENDS
        "${CMAKE_SOURCE_DIR}/assets/models/zombie/*"
        "${CMAKE_SOURCE_DIR}/assets/weapons/*.glb"
        "${CMAKE_SOURCE_DIR}/assets/weapons/*.cfg"
        "${CMAKE_SOURCE_DIR}/assets/sounds/fire_*.wav"
        "${CMAKE_SOURCE_DIR}/assets/sounds/step*.wav"
        "${CMAKE_SOURCE_DIR}/assets/sounds/land*.wav"
        "${CMAKE_SOURCE_DIR}/assets/sounds/glass.wav"
        "${CMAKE_SOURCE_DIR}/assets/sounds/crate.wav"
        "${CMAKE_SOURCE_DIR}/assets/sounds/jumppad.wav"
        "${CMAKE_SOURCE_DIR}/assets/sounds/teleport.wav"
        "${CMAKE_SOURCE_DIR}/assets/score/*.wav"
        "${CMAKE_SOURCE_DIR}/assets/sounds/zombie_*.wav")
    find_package(Python3 REQUIRED COMPONENTS Interpreter)
    file(GLOB arena_files CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/assets/maps/*.glb")
    set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${arena_files})
    set(web_packages "")
    foreach(arena IN LISTS arena_files)
        get_filename_component(name "${arena}" NAME)
        if(NOT name MATCHES "^[a-zA-Z0-9_-]+[.]glb$")
            message(FATAL_ERROR "Invalid arena package name: ${name}")
        endif()
        file(SHA256 "${arena}" digest)
        string(APPEND web_packages "{\"maps/${name}\", \"${digest}\"},\n")
    endforeach()
    file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/web_packages.inc" CONTENT "${web_packages}")
    target_include_directories(fps_client PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
    set(web_files favicon.ico app.webmanifest icon-192.png icon-512.png sw.js pwa.js)
    list(TRANSFORM web_files PREPEND "${CMAKE_SOURCE_DIR}/web/")
    set(build_id "${CMAKE_SOURCE_DIR}/tools/web_build_id.py")
    set_property(TARGET fps_client APPEND PROPERTY LINK_DEPENDS
        ${arena_files}
        ${web_files}
        "${build_id}"
        ${weapon_files}
        "${CMAKE_SOURCE_DIR}/assets/name_cards.txt"
        "${CMAKE_SOURCE_DIR}/assets/models/attachments.glb"
        "${CMAKE_SOURCE_DIR}/assets/textures/decals.png"
        "${CMAKE_SOURCE_DIR}/assets/textures/decals_sprays.png"
        "${fps_shell}"
        "${CMAKE_SOURCE_DIR}/assets/ui/lobby.jpg"
        "${CMAKE_SOURCE_DIR}/assets/ui/Barlow-SemiBold.ttf"
        "${CMAKE_SOURCE_DIR}/assets/ui/BarlowCondensed-Bold.ttf")

    # Generate the ID last, from the exact bytes the worker will serve.
    set(site "$<TARGET_FILE_DIR:fps_client>")
    add_custom_command(TARGET fps_client POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different ${web_files} "${site}"
        COMMAND ${CMAKE_COMMAND} -E make_directory "${site}/maps"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different ${arena_files} "${site}/maps"
        COMMAND "${Python3_EXECUTABLE}" "${build_id}" "${site}"
        COMMENT "Staging the installable client and arena packages"
        VERBATIM)
endif()

endif()  # FPS_BUILD_CLIENT

# The dedicated server is native-only (no browser build).
if(NOT EMSCRIPTEN)
    # The executable is now only the parts that are inherently untestable:
    # argument parsing, asset loading off disk, and the run loop.
    add_executable(fps_server
        server/main.cpp
    )
    target_link_libraries(fps_server PRIVATE fps::game_server)
    if(FPS_PACKAGE_CLIENT AND MSVC)
        target_sources(fps_server PRIVATE desktop/utf8.manifest)
    endif()
    fps_set_warnings(fps_server)
    fps_enable_sanitizers(fps_server)

    # Offline data collection, with the same simulation and assets as fps_server.
    add_executable(fps_balance_sim EXCLUDE_FROM_ALL server/balance_sim.cpp)
    target_link_libraries(fps_balance_sim PRIVATE fps::game_server)
    fps_set_warnings(fps_balance_sim)
    fps_enable_sanitizers(fps_balance_sim)
endif()
