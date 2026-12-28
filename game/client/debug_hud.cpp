#include "game/client/debug_hud.h"

#include <imgui.h>

#include <cmath>
#include <cstddef>

#include "engine/net/transport.h"
#include "game/client/net_client.h"
#include "game/client/settings.h"
#include "game/client/snapshot_reconciliation.h"
#include "game/shared/player_movement.h"

namespace game {

void DebugHud::sample(double seconds) {
    frame_ms_history[frame_ms_cursor] = static_cast<float>(seconds * 1000.0);
    frame_ms_cursor = (frame_ms_cursor + 1) % frame_ms_history.size();
}

void DebugHud::draw(int draw_calls, const PlayerState& player, const NetClient* net,
                    std::size_t pending_inputs, const PredictionErrors& errors,
                    eng::NetSimConfig& sim_config, bool& draw_physics, bool& fly_mode,
                    Settings& settings, const eng::PostFx& postfx,
                    eng::PostFx::Settings& postfx_settings, eng::Sky::Params& sky_params) const {
    ImGui::SetNextWindowPos({10, 10}, ImGuiCond_FirstUseEver);
    ImGui::Begin("Debug");
    ImGui::Text("%.1f fps (%.2f ms)", ImGui::GetIO().Framerate, 1000.0f / ImGui::GetIO().Framerate);
    ImGui::PlotLines("frame ms", frame_ms_history.data(), static_cast<int>(frame_ms_history.size()),
                     static_cast<int>(frame_ms_cursor), nullptr, 0.0f, 33.3f, {220, 60});
    ImGui::Text("draw calls: %d", draw_calls);
    ImGui::Text("pos: (%.2f, %.2f, %.2f)", player.position.x, player.position.y, player.position.z);
    ImGui::Text("vel: (%.2f, %.2f, %.2f) |h|=%.2f", player.velocity.x, player.velocity.y,
                player.velocity.z, std::hypot(player.velocity.x, player.velocity.z));
    ImGui::Text("on_ground: %s", player.on_ground ? "yes" : "no");
    if (net) {
        ImGui::Separator();
        ImGui::Text("net: %s | id %u | rtt %u ms", net->state_name(), net->my_id(), net->rtt_ms());
        ImGui::Text("server tick %u | acked input %u | pending %zu", net->server_tick(),
                    net->last_processed_input(), pending_inputs);
        ImGui::Text("players %zu | rx %llu B tx %llu B", net->players().size(),
                    static_cast<unsigned long long>(net->stats().bytes_received),
                    static_cast<unsigned long long>(net->stats().bytes_sent));
        ImGui::Text("prediction error: %.4f m", errors.last);
        ImGui::PlotLines("pred err", errors.history.data(), static_cast<int>(errors.history.size()),
                         static_cast<int>(errors.cursor), nullptr, 0.0f, 0.5f, {220, 50});
        if (ImGui::CollapsingHeader("network simulation")) {
            ImGui::SliderInt("latency ms (one-way)", &sim_config.latency_ms, 0, 300);
            ImGui::SliderInt("jitter ms", &sim_config.jitter_ms, 0, 100);
            ImGui::SliderFloat("loss %%", &sim_config.loss_percent, 0.0f, 30.0f);
        }
    }
    ImGui::Checkbox("physics debug (F3)", &draw_physics);
    ImGui::Checkbox("fly mode (F1)", &fly_mode);

    if (ImGui::CollapsingHeader("post-processing")) {
        ImGui::Text("scene target: %dx%d %s", postfx.width(), postfx.height(),
                    postfx.hdr() ? "RGBA16F" : "RGBA8 (no HDR)");
        ImGui::Checkbox("bloom", &settings.bloom);
        ImGui::SameLine();
        ImGui::Checkbox("fxaa", &settings.fxaa);
        ImGui::SliderFloat("exposure", &postfx_settings.exposure, 0.1f, 4.0f);
        ImGui::SliderFloat("bloom threshold", &postfx_settings.bloom_threshold, 0.0f, 4.0f);
        ImGui::SliderFloat("bloom knee", &postfx_settings.bloom_knee, 0.0f, 1.0f);
        ImGui::SliderFloat("bloom intensity", &postfx_settings.bloom_intensity, 0.0f, 2.0f);
    }

    if (ImGui::CollapsingHeader("sky")) {
        ImGui::ColorEdit3("horizon", &sky_params.horizon_color.x);
        ImGui::ColorEdit3("zenith", &sky_params.zenith_color.x);
        ImGui::ColorEdit3("sun", &sky_params.sun_color.x);
        // Sun intensity ranges well past 1.0 because the disc is the only
        // thing in the sky the bright pass is meant to catch.
        ImGui::SliderFloat("sun intensity", &sky_params.sun_intensity, 0.0f, 40.0f);
        ImGui::SliderFloat("sun radius", &sky_params.sun_angular_radius, 0.005f, 0.15f);
        ImGui::SliderFloat("halo intensity", &sky_params.halo_intensity, 0.0f, 0.5f);
    }
    ImGui::TextDisabled("F2 closes diagnostics");
    ImGui::End();
}

}  // namespace game
