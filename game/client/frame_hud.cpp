#include "game/client/frame_hud.h"

#include <imgui.h>
#include <glm/glm.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <deque>
#include <span>

#include "engine/audio/audio_engine.h"
#include "engine/platform/input.h"
#include "engine/rendering/camera.h"
#include "game/client/class_ui.h"
#include "game/client/client_args.h"
#include "game/client/damage_cues.h"
#include "game/client/grenade_hud.h"
#include "game/client/highlight_playback.h"
#include "game/client/hit_feedback.h"
#include "game/client/hotbar.h"
#include "game/client/hud_display.h"
#include "game/client/interaction_hud.h"
#include "game/client/library_ui.h"
#include "game/client/match_audio.h"
#include "game/client/match_events.h"
#include "game/client/match_hud.h"
#include "game/client/minimap_view.h"
#include "game/client/moderation_ui.h"
#include "game/client/net_client.h"
#include "game/client/pickup_items.h"
#include "game/client/ping_hud.h"
#include "game/client/replay_session.h"
#include "game/client/results_controls.h"
#include "game/client/search_hud.h"
#include "game/client/settings.h"
#include "game/client/sound_cues.h"
#include "game/client/spectator_hud.h"
#include "game/client/streak_hud.h"
#include "game/client/surf_practice.h"
#include "game/client/survival_hud.h"
#include "game/client/tactical_effects.h"
#include "game/client/theater_hud.h"
#include "game/client/touch_hud.h"
#include "game/client/tutorial_hud.h"
#include "game/client/ui.h"
#include "game/shared/hitscan.h"
#include "game/shared/input_command.h"
#include "game/shared/interaction.h"
#include "game/shared/map_markers.h"
#include "game/shared/player_movement.h"
#include "game/shared/protocol.h"
#include "game/shared/weapon.h"

namespace game {

bool draw_replay_controls(ReplaySession& playback, Theater& theater, const Settings& settings,
                          const eng::InputState& input) {
    draw_theater_hud(playback.cursor, theater, playback.feed, settings);
    return theater.draw(playback.replay, playback.cursor.tick(), playback.names, input);
}

FrameHud::FrameHud(HudView view, HudVisibility visibility, NetClient* net, HudBindings hints,
                   const eng::InputState& input, const TouchInput& touch)
    : view_(view),
      visible_(visibility),
      net_(net),
      hints_(hints),
      input_(input),
      touch_(touch),
      hardcore_(net && !net->spectator() && net->rules().hardcore),
      first_vertex_(ImGui::GetBackgroundDrawList()->VtxBuffer.Size) {}

void FrameHud::draw_map(MinimapView& minimap, const SpectatorView& spectator,
                        const PingMarkers& pings, bool chat_open, const ClientArgs& args) const {
    const auto& settings = hints_.settings;
    if (settings.hud.minimal || !settings.minimap || visible_.menu || visible_.debug ||
        visible_.scores || visible_.highlight || visible_.kill_cam || chat_open)
        return;

    const auto& v = view_;
    if (net_ && !net_->rules().hardcore && !net_->paused() && !net_->buy_phase()) {
        minimap.draw(*net_, net_->spectator() ? spectator.follow() : v.watching, v.camera,
                     v.player.position, v.movement, v.render_tick, v.world, pings, settings,
                     v.markers, hints_.touch, args.minimap_trace);
    } else if ((visible_.mode == ClientMode::Offline && !visible_.flying) ||
               (visible_.mode == ClientMode::MapPreview && args.screenshot_minimap)) {
        const auto feet = visible_.flying
                              ? v.camera.position - glm::vec3{0, v.movement.eye_height, 0}
                              : v.player.position;
        minimap.hud.draw({feet, v.camera.yaw}, settings, nullptr, v.markers, hints_.touch);
    }
}

void FrameHud::draw_door() const {
    const auto& v = view_;
    draw_door_prompt(v.camera, hints_, net_, v.markers.traversal, v.world, v.player, v.movement,
                     v.open_doors, v.yaw, v.pitch);
}

void FrameHud::draw_objectives(const InputCommand& command) const {
    const auto& v = view_;
    const auto& net = *net_;
    const auto& settings = hints_.settings;
    const bool holding_use =
        visible_.active_inputs && has_button(command, Button::Use) &&
        (settings.held(input_, Action::Use) || settings.held(input_, PadAction::Interact) ||
         touch_.held(TouchButton::Use));
    const bool moving = moving_for_interaction(v.player, command);
    const auto mode = net.match_mode();
    const bool warmup = net.match_phase() == MatchPhase::Warmup;
    if (!warmup && mode == MatchMode::Search) {
        draw_search_hud(net, v.camera, v.watching, v.markers.sites, hints_, v.player, holding_use,
                        moving);
    } else if (!warmup && coop_mode(mode)) {
        draw_survival_hud(net, v.watching, settings, hints_.touch, hints_.controller, v.markers,
                          v.world, v.player, view_direction(v.yaw, v.pitch), v.loadout, v.arsenal,
                          v.camera, holding_use, moving);
    } else {
        draw_match_hud(net, v.camera, v.render_tick, v.markers.objectives, hints_);
    }

    // Preserve Use priority and the prompts available in hardcore matches.
    if (visible_.active_inputs && net.self_alive() && !net.combat_frozen()) {
        draw_door();
        if (mode == MatchMode::Search && net.match_phase() == MatchPhase::Playing)
            search_ui::draw_bomb_pickup(v.camera, net, v.player);
    }
    if (!hardcore_ && !coop_mode(mode) && !round_mode(mode) && !party_mode(mode))
        draw_pickup_hud(net, v.camera, v.markers.pickups, hints_.touch, settings, v.world,
                        v.loadout, v.arsenal, visible_.active_inputs && net.self_alive());
}

void FrameHud::draw_mode(const HighlightPlayback& highlight, const SpectatorView& spectator,
                         const PingMarkers& pings, const InputCommand& command, bool tutorial,
                         bool chat_open, const eng::AudioEngine* cue_source) const {
    if (visible_.mode == ClientMode::Offline && visible_.active_inputs && !tutorial)
        draw_door();
    if (visible_.menu)
        return;
    if (visible_.highlight) {
        highlight.draw_card(hints_);
        return;
    }
    if (!net_ || visible_.scores)
        return;

    const auto& v = view_;
    const auto& settings = hints_.settings;
    if (net_->match_mode() == MatchMode::Zombies)
        draw_zombie_hazards(*net_, v.camera.position - glm::vec3{0, v.movement.eye_height, 0},
                            v.camera.yaw, settings, hints_.touch);
    if (net_->spectator()) {
        draw_spectator_hud(*net_, spectator, settings);
        draw_nameplates(*net_, v.camera, v.world, v.render_tick, v.watching);
        return;
    }

    draw_objectives(command);
    if (!hardcore_ && cue_source && !visible_.kill_cam)
        draw_sound_cues(sound_cues(cue_source->playing_sounds(), v.camera.position, v.camera.yaw));
    if (!hardcore_ && net_->rules().killstreaks)
        draw_streak_hud(*net_, v.camera, settings, hints_.touch, hints_.controller);
    if (!chat_open && !visible_.debug)
        draw_class_picker(*net_, settings, hints_.touch, hints_.controller);
    if (!hardcore_ && !visible_.kill_cam) {
        draw_nameplates(*net_, v.camera, v.world, v.render_tick, v.watching);
        draw_ping_markers(v.camera, pings);
    }
    net_->voice().draw_mic();
}

ResultsAction FrameHud::draw_panels(const std::deque<KillFeedEntry>& feed, bool rating_order,
                                    const HighlightPlayback& highlight, bool local, bool chat_open,
                                    bool results_enabled, bool pad_view) const {
    if (!net_ || visible_.menu || visible_.highlight)
        return ResultsAction::None;
    draw_match_panels(*net_, feed, visible_.scores,
                      touch_.scoreboard ? touch_.ranking_drag() : rating_order, touch_.scoreboard,
                      hints_);
    if (net_->spectator() || net_->match_phase() != MatchPhase::Ended || chat_open ||
        visible_.debug)
        return ResultsAction::None;
    return draw_results_controls(*net_, input_, local, highlight.can_replay(*net_), results_enabled,
                                 pad_view || input_.gamepad_connected(), hints_.touch);
}

void FrameHud::draw_chat(const ShopControls& shop, const std::deque<ChatEntry>& log, double time,
                         bool& open, bool& focus, std::span<char> buffer) const {
    if (!net_ || visible_.menu || visible_.highlight)
        return;
    if (!visible_.scores && net_->buy_phase() && net_->self_alive())
        search_ui::draw_shop(*net_, hints_.settings, shop, hints_.touch,
                             input_.gamepad_connected());
    draw_match_chat(*net_, log, time, open, focus, buffer, visible_.scores, hints_);
}

void FrameHud::draw_feedback(const DamageCues& cues, const HitFeedback& hits) const {
    if (visible_.menu || visible_.scores || visible_.mode == ClientMode::Replay)
        return;
    auto& draw = *ImGui::GetBackgroundDrawList();
    if (!hardcore_ && !visible_.flying && (!net_ || net_->self_alive())) {
        const auto size = ImGui::GetIO().DisplaySize;
        if (net_ && !net_->spectator()) {
            const glm::vec3 chest =
                view_.player.position + glm::vec3{0, eye_height_for(view_.player) * 0.6f, 0};
            draw_damage_cues(cues, *net_, view_.world, chest, view_.camera.yaw);
        }
        hits.draw(draw, {size.x * 0.5f, size.y * 0.5f}, hints_.settings);
    }
    // Stop the first opacity range before the scope and reticle.
    if (!visible_.highlight && !visible_.debug &&
        (!net_ || (!net_->spectator() && net_->self_alive() && !net_->buy_phase()))) {
        if (hints_.settings.hud.performance)
            draw_performance(hints_.settings, hints_.touch, net_);
        fade_hud(draw, first_vertex_, hints_.settings.hud.opacity);
    }
}

void FrameHud::draw_sights(Attachment optic, float ads) const {
    const auto& player = view_.player;
    const auto& movement = view_.movement;
    const auto& loadout = view_.loadout;
    const auto& arsenal = view_.arsenal;
    const auto& settings = hints_.settings;
    ImDrawList* overlay = ImGui::GetBackgroundDrawList();
    const ImVec2 center{ImGui::GetIO().DisplaySize.x * 0.5f, ImGui::GetIO().DisplaySize.y * 0.5f};

    // Which weapon is actually raised. Online this is the predicted
    // loadout (M57), so a switch shows on the tick it is made.
    const std::uint8_t hud_slot = loadout.slot;
    const WeaponConfig& hud_weapon = arsenal.at(hud_slot);

    // Crosshair gap tracks the weapon's spread and opens up while
    // moving, so the reticle communicates actual accuracy.
    const float speed_frac = std::clamp(std::hypot(player.velocity.x, player.velocity.z) /
                                            (movement.max_speed * movement.sprint_multiplier),
                                        0.0f, 1.0f);
    // The gap tracks the cone the server will actually roll, so
    // raising the sights visibly tightens the reticle by the same
    // amount it tightens the shot.
    const float aimed_spread = effective_spread_degrees(hud_weapon, loadout.ads_fraction);
    const float gap = 4.0f + aimed_spread * 1.6f + speed_frac * 5.0f;

    // A weapon that more than halves the FOV is a scope, not a set of
    // iron sights, and gets a scope's reticle instead of the hip-fire
    // one. The two cross-fade on ads_fraction so neither is ever
    // drawn on top of the other.
    const float scope = hud_weapon.ads_fov_scale <= 0.5f ? loadout.ads_fraction : 0.0f;
    const auto reticle_alpha = [](float a) {
        return static_cast<int>(std::clamp(a, 0.0f, 1.0f) * 255.0f);
    };

    if (!hardcore_)
        ui::draw_reticle(*overlay, center, gap, 1.0f - (optic == Attachment::RedDot ? ads : scope),
                         settings);

    if (scope > 0.0f) {
        const ImVec2 display = ImGui::GetIO().DisplaySize;
        const float radius = std::min(display.x, display.y) * 0.42f;
        // Heavy ring plus hairlines out to the edges. Cheap, and it
        // reads as an optic without pretending to be real vignetting
        // -- which would need a shader pass, and this draws over the
        // already-resolved frame.
        overlay->AddCircle(center, radius, IM_COL32(10, 10, 12, reticle_alpha(0.92f * scope)), 96,
                           std::max(6.0f, radius * 0.06f));
        const ImU32 hair = IM_COL32(20, 22, 20, reticle_alpha(0.85f * scope));
        overlay->AddLine({center.x - radius, center.y}, {center.x - gap * 1.5f, center.y}, hair,
                         1.5f);
        overlay->AddLine({center.x + gap * 1.5f, center.y}, {center.x + radius, center.y}, hair,
                         1.5f);
        overlay->AddLine({center.x, center.y - radius}, {center.x, center.y - gap * 1.5f}, hair,
                         1.5f);
        overlay->AddLine({center.x, center.y + gap * 1.5f}, {center.x, center.y + radius}, hair,
                         1.5f);
        overlay->AddCircleFilled(center, 1.6f, IM_COL32(230, 40, 40, reticle_alpha(scope)), 12);
    }
}

namespace {

void draw_damage_numbers(ImDrawList& overlay, const eng::Camera& camera,
                         std::span<const DamageNumber> damage_numbers) {
    const glm::mat4 view_proj = camera.view_projection();
    for (const DamageNumber& number : damage_numbers) {
        const glm::vec4 clip = view_proj * glm::vec4(number.world, 1.0f);
        if (clip.w <= 0.0f) {
            continue;  // behind the camera
        }
        const glm::vec3 ndc = glm::vec3(clip) / clip.w;
        const ImVec2 screen{(ndc.x * 0.5f + 0.5f) * ImGui::GetIO().DisplaySize.x,
                            (1.0f - (ndc.y * 0.5f + 0.5f)) * ImGui::GetIO().DisplaySize.y};
        const float fade = std::clamp(number.ttl / 1.1f, 0.0f, 1.0f);
        char text[16];
        std::snprintf(text, sizeof(text), "%.0f", number.amount);
        overlay.AddText(nullptr, 20.0f, {screen.x + 1.0f, screen.y + 1.0f},
                        IM_COL32(0, 0, 0, static_cast<int>(180 * fade)), text);
        overlay.AddText(nullptr, 20.0f, screen,
                        IM_COL32(255, 220, 90, static_cast<int>(255 * fade)), text);
    }
}

}  // namespace

void FrameHud::draw_inventory(const Hotbar& hotbar, Attachment optic, float ads,
                              std::span<const DamageNumber> numbers, int kills, int deaths,
                              const Tutorial* tutorial, bool training_grenade) const {
    // A replay has no local player whose health, ammo or score we could show.
    if (visible_.flying || visible_.menu || visible_.mode == ClientMode::Replay ||
        visible_.scores || (net_ && (!net_->self_alive() || net_->combat_frozen())))
        return;
    if (visible_.mode == ClientMode::Surf) {
        draw_surf_practice(hints_, view_.map_path, view_.player, view_.markers, view_.surf_run,
                           view_.surf_records);
        return;
    }
    draw_sights(optic, ads);
    if (!hardcore_) {
        auto& overlay = *ImGui::GetBackgroundDrawList();
        const int inventory_first = overlay.VtxBuffer.Size;
        draw_damage_numbers(overlay, view_.camera, numbers);
        GrenadeHud grenades;
        if (net_) {
            grenades = GrenadeHud::match(net_->rules().grenades, net_->fixed_loadout(),
                                         net_->self_grenades(), net_->self_cooking(),
                                         net_->self_tactical());
        } else if (tutorial && tutorial->lesson == Lesson::Frag) {
            grenades = GrenadeHud::lesson(training_grenade);
        }
        grenades.controller = hints_.controller;
        grenades.touch = hints_.touch;
        draw_player_hud(view_.player, view_.loadout, view_.arsenal, net_, kills, deaths,
                        tutorial != nullptr, hints_.settings, hotbar, grenades);
        fade_hud(overlay, inventory_first, hints_.settings.hud.opacity);
    }
    if (tutorial)
        draw_tutorial(
            *tutorial, view_.camera, hints_.settings, view_.player, view_.loadout, view_.arsenal,
            hints_.touch,
            hints_.controller || (tutorial->lesson == Lesson::Look && input_.gamepad_connected()));
}

void FrameHud::draw_foreground(const PingWheel& wheel, const TouchCircle& menu_button,
                               const MatchAudio& audio, bool chat_open, bool local) const {
    if (net_ && !visible_.menu && !visible_.highlight) {
        if (!net_->spectator() && !visible_.scores && can_ping(*net_))
            draw_ping_wheel(wheel);
        if (!net_->paused())
            draw_flash(net_->flash_strength());
    }
    if (hints_.touch && !visible_.menu && !visible_.highlight && !visible_.flying && !chat_open &&
        visible_.mode != ClientMode::Replay) {
        if (net_ && (net_->spectator() || net_->paused() || visible_.scores)) {
            if (menu_button.radius > 0)
                draw_touch_button(*ImGui::GetForegroundDrawList(), TouchButton::Menu,
                                  {menu_button.center.x, menu_button.center.y}, menu_button.radius,
                                  false);
        } else {
            draw_touch_hud(touch_);
        }
    }
    if (net_ && !local && !visible_.menu)
        draw_library_feedback(*net_);
    if (net_ && !local)
        draw_moderation_feedback(net_->moderation(), visible_.menu);
    if (net_ && !visible_.menu && !chat_open)
        audio.draw_caption(!visible_.scores && net_->buy_phase() && net_->self_alive());
}

}  // namespace game
