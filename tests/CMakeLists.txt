include(FetchContent)

FetchContent_Declare(
    Catch2
    GIT_REPOSITORY https://github.com/catchorg/Catch2.git
    GIT_TAG v3.8.0
    GIT_SHALLOW TRUE
)
FetchContent_MakeAvailable(Catch2)

add_executable(engine_tests
    animation/skeleton_tests.cpp
    assets/gltf_loader_tests.cpp
    assets/paths_tests.cpp
    audio/audio_listener_tests.cpp
    audio/mix_tests.cpp
    client/announcer_tests.cpp
    audio/occlusion_tests.cpp
    client/moving_scenery_tests.cpp
    client/sound_cues_tests.cpp
    game/survival_tests.cpp
    game/zombie_economy_tests.cpp
    game/zombies_tests.cpp
    game/surface_tests.cpp
    client/atmosphere_tests.cpp
    client/gamepad_tests.cpp
    client/grenade_hud_tests.cpp
    client/combat_feedback_tests.cpp
    client/damage_cues_tests.cpp
    client/rocket_view_tests.cpp
    client/weapon_effects_tests.cpp
    client/ping_tests.cpp
    client/mode_display_tests.cpp
    client/duel_hud_tests.cpp
    client/zombie_tracks_tests.cpp
    client/zombie_animation_tests.cpp
    client/horde_batch_tests.cpp
    client/frame_study_tests.cpp
    client/minimap_plan_tests.cpp
    client/minimap_contacts_tests.cpp
    client/settings_tests.cpp
    client/tutorial_tests.cpp
    client/update_retry_tests.cpp
    client/challenge_feed_tests.cpp
    client/results_tests.cpp
    client/results_actions_tests.cpp
    client/highlight_playback_tests.cpp
    client/cosmetic_picker_tests.cpp
    client/moderation_state_tests.cpp
    client/library_state_tests.cpp
    client/server_address_tests.cpp
    client/touch_tests.cpp
    client/hud_bindings_tests.cpp
    client/pickup_prompt_tests.cpp
    client/search_prompts_tests.cpp
    client/hud_layout_tests.cpp
    client/hud_colours_tests.cpp
    client/snapshot_loss_tests.cpp
    client/control_preferences_tests.cpp
    client/voice_jitter_tests.cpp
    core/input_tests.cpp
    core/log_tests.cpp
    core/time_tests.cpp
    core/version_tests.cpp
    game/breakables_tests.cpp
    game/series_tests.cpp
    game/aim_review_tests.cpp
    game/arsenal_tests.cpp
    game/bot_tests.cpp
    game/bot_tactics_tests.cpp
    game/ping_tests.cpp
    game/grenade_tests.cpp
    game/footsteps_tests.cpp
    game/hitscan_tests.cpp
    game/highlight_tests.cpp
    game/interpolation_tests.cpp
    game/kill_cam_tests.cpp
    game/lag_comp_tests.cpp
    game/box_geometry_tests.cpp
    game/box_map_tests.cpp
    game/map_share_tests.cpp
    game/map_chunks_tests.cpp
    game/map_lighting_tests.cpp
    game/map_geometry_tests.cpp
    game/map_markers_tests.cpp
    game/duel_tests.cpp
    game/match_flow_tests.cpp
    game/nav_tests.cpp
    game/nav_layers_tests.cpp
    game/nav_regression_tests.cpp
    game/objectives_tests.cpp
    game/challenges_tests.cpp
    game/input_queue_tests.cpp
    game/profile_tests.cpp
    game/cosmetics_tests.cpp
    game/rating_tests.cpp
    game/player_class_tests.cpp
    game/attachment_tests.cpp
    game/player_color_tests.cpp
    game/player_movement_tests.cpp
    game/surf_tests.cpp
    game/surf_run_tests.cpp
    game/surf_ghost_tests.cpp
    game/surf_course_tests.cpp
    game/prediction_tests.cpp
    game/replay_tests.cpp
    game/house_rules_tests.cpp
    client/house_presets_tests.cpp
    game/spectator_view_tests.cpp
    game/theater_tests.cpp
    game/rocket_tests.cpp
    game/shot_prediction_tests.cpp
    game/visibility_tests.cpp
    game/weapon_tests.cpp
    net/byte_buffer_tests.cpp
    net/composite_transport_tests.cpp
    net/loopback_tests.cpp
    net/protocol_tests.cpp
    net/snapshot_history_tests.cpp
    net/transport_tests.cpp
    net/websocket_host_tests.cpp
    physics/ragdoll_tests.cpp
    rendering/camera_tests.cpp
    rendering/decal_tests.cpp
    rendering/environment_tests.cpp
    rendering/light_tests.cpp
    rendering/mesh_data_tests.cpp
    rendering/particle_tests.cpp
    rendering/postfx_tests.cpp
    scene/scene_tests.cpp
)

# The server library now also powers the local client. The standalone
# server tests still use native filesystem and signalling fixtures.
target_link_libraries(engine_tests PRIVATE fps::game_server)
if(NOT EMSCRIPTEN)
    target_sources(engine_tests PRIVATE fuzz/cases.cpp fuzz/corpus_tests.cpp)
    target_compile_definitions(engine_tests PRIVATE FPS_CORPUS_ROOT="${CMAKE_CURRENT_SOURCE_DIR}/fuzz")
endif()
if(FPS_BUILD_CLIENT OR FPS_BUILD_FUZZERS)
    target_compile_definitions(engine_tests PRIVATE FPS_TEST_VOICE)
    target_link_libraries(engine_tests PRIVATE game_voice_codec)
endif()
if(NOT EMSCRIPTEN)
    # game_shared already links the JSON reader. Expose its headers to the
    # JSONL tests without putting the static archive on the link line twice.
    target_include_directories(engine_tests SYSTEM PRIVATE
        "$<TARGET_PROPERTY:fps_json,INTERFACE_INCLUDE_DIRECTORIES>")
    target_sources(engine_tests PRIVATE
        server/loopback_match_tests.cpp
        server/room_router_tests.cpp
        server/spectator_stream_tests.cpp
        server/moderation_tests.cpp
        server/map_library_tests.cpp
        server/vote_kick_tests.cpp
        server/server_game_tests.cpp
        server/zombie_live_join_tests.cpp
        server/balance_archive_tests.cpp
        server/replay_archive_tests.cpp
        server/signalling_router_tests.cpp
        server/stats_store_tests.cpp
    )
endif()
# The WebRTC tests drive libdatachannel directly as the client half, so they
# only exist when the transport is built.
if(FPS_ENABLE_WEBRTC)
    target_sources(engine_tests PRIVATE net/webrtc_host_tests.cpp)
    target_link_libraries(engine_tests PRIVATE LibDataChannel::LibDataChannelStatic)
endif()

if(FPS_BUILD_CLIENT)
    target_sources(engine_tests PRIVATE client/voice_codec_tests.cpp)
    if(NOT EMSCRIPTEN)
        target_sources(engine_tests PRIVATE net/native_websocket_tests.cpp client/user_data_tests.cpp
            client/surf_records_tests.cpp)
        target_link_libraries(engine_tests PRIVATE desktop_transport)
        add_executable(tls_probe net/tls_probe.cpp)
        target_link_libraries(tls_probe PRIVATE fps::game_shared desktop_transport)
        fps_set_warnings(tls_probe)
        fps_enable_sanitizers(tls_probe)
        if(UNIX)
            find_package(Python3 COMPONENTS Interpreter)
            find_program(FPS_OPENSSL_TOOL openssl HINTS
                /opt/homebrew/opt/openssl@3/bin /usr/local/opt/openssl@3/bin)
            if(Python3_Interpreter_FOUND AND FPS_OPENSSL_TOOL)
                add_test(NAME tls_loopback COMMAND "${Python3_EXECUTABLE}"
                    "${CMAKE_CURRENT_SOURCE_DIR}/net/tls_loopback.py"
                    "$<TARGET_FILE:tls_probe>" "${FPS_OPENSSL_TOOL}")
            endif()
        endif()
    endif()
endif()
target_link_libraries(engine_tests PRIVATE Catch2::Catch2WithMain fps::game_client_core)
fps_set_warnings(engine_tests)
fps_enable_sanitizers(engine_tests)

list(APPEND CMAKE_MODULE_PATH "${catch2_SOURCE_DIR}/extras")
include(Catch)
catch_discover_tests(engine_tests)
