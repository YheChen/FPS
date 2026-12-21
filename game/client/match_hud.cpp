#include "game/client/match_hud.h"

#include <imgui.h>

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <format>
#include <optional>
#include <string>
#include <string_view>

#include "game/client/competition_hud.h"
#include "game/client/cosmetic_art.h"
#include "game/client/duel_hud.h"
#include "game/client/match_panels.h"
#include "game/client/mode_display.h"
#include "game/client/ping.h"
#include "game/client/ui.h"
#include "game/shared/cosmetics.h"
#include "game/shared/grenade.h"
#include "game/shared/objectives.h"
#include "game/shared/player_color.h"
#include "game/shared/series.h"
#include "game/shared/weapon.h"

namespace game {
namespace {

constexpr glm::vec3 kNeutral{0.98f, 0.88f, 0.50f};

// Lift the darker body colours for text, which covers only a few pixels.
glm::vec3 accent(Team team) {
    return glm::mix(ui::team_tint(team), glm::vec3(1.0f), 0.35f);
}

ImU32 tint(const glm::vec3& color) {
    return ImGui::ColorConvertFloat4ToU32({color.r, color.g, color.b, 1.0f});
}

std::string uppercase(std::string value) {
    for (char& c : value) {
        c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    }
    return value;
}

// HUD layout uses local coordinates in 720p units. Keep small labels readable
// at the normal scale floor, but let the two corner plates fit a narrow window.
float hud_scale() {
    return std::min(ui::scale(), ImGui::GetIO().DisplaySize.x / 480.0f);
}

struct Block {
    ImDrawList* draw;
    ImVec2 origin;
    float s;

    ImVec2 at(float x, float y) const { return {origin.x + x * s, origin.y + y * s}; }

    void rect(float x, float y, float w, float h, ImU32 color) const {
        draw->AddRectFilled(at(x, y), at(x + w, y + h), color);
    }

    void label(float x, float y, float size, ImU32 color, std::string_view value,
               float align = 0.5f, float limit = 0.0f) const {
        float pixels = size * s;
        if (limit > 0) {
            const float width = ui::measure(pixels, value, true).x;
            if (width > limit * s) {
                pixels *= limit * s / width;
            }
        }
        ui::text(draw, at(x, y), pixels, color, value, {align, 0.5f}, true);
    }

    void meter(float width, float fraction, ImU32 color, int divisions) const {
        const float w = width - 28;
        rect(14, 51, w, 6, ui::line);
        rect(14, 51, w * std::clamp(fraction, 0.0f, 1.0f), 6, color);
        for (int i = 1; i < divisions; ++i) {
            const float x = 14 + w * static_cast<float>(i) / static_cast<float>(divisions);
            rect(x - 0.75f, 51, 1.5f, 6, ui::ink);
        }
    }
};

NetClient::Scores local_scores(const NetClient& net) {
    const auto it = net.scores().find(net.my_id());
    return it != net.scores().end() ? it->second : NetClient::Scores{};
}

void draw_health(const Block& b, const NetClient* net) {
    const float health = net ? net->self_health() : 100.0f;
    const float base = net && net->infected() ? static_cast<float>(kInfectedHealth) : 100.0f;
    const float bonus =
        net && has_zombie_perk(net->zombie_perks(), ZombiePerk::Hull) ? kZombieHullBonus : 0.0f;
    const float maximum = net ? base * net->rules().health_scale + bonus : base;
    const bool low = health <= maximum * 0.25f;
    const ImU32 color = low ? ui::danger : ui::accent;
    const float w = net ? 216.0f : 126.0f;
    b.rect(0, 0, w, 68, ui::panel);
    b.rect(14, 23, 22, 7, color);
    b.rect(21.5f, 15.5f, 7, 22, color);
    b.label(77, 25, 42, low ? color : ui::white, std::format("{:.0f}", std::ceil(health)), 0.5f,
            68);
    b.meter(w, health / maximum, color, static_cast<int>(maximum / 10.0f));
    if (net) {
        const auto score = local_scores(*net);
        b.rect(119, 12, 1, 28, ui::line);
        b.label(144, 18, 20, ui::white, std::to_string(score.kills), 0.5f, 38);
        b.label(188, 18, 20, ui::white, std::to_string(score.deaths), 0.5f, 38);
        b.label(144, 36, 13, ui::muted, "KILLS");
        b.label(188, 36, 13, ui::muted, "DEATHS", 0.5f, 42);
    }
}

void draw_inventory(const Block& b, const WeaponConfig& config, const Loadout& loadout,
                    const NetClient* net) {
    const auto& state = loadout.weapons[loadout.slot];
    const bool reloading = state.reloading();
    const bool low = !config.melee && !reloading && state.ammo <= config.magazine_size / 5;
    const ImU32 color = low ? ui::danger : ui::accent;
    b.rect(0, 0, 216, 68, ui::panel);
    if (loadout.chamber) {
        // The pistol's single round is still relevant with the knife raised.
        const bool loaded = loadout.weapons[kPistolSlot].ammo > 0;
        b.label(14, 17, 19, ui::white, uppercase(config.name), 0, 94);
        b.label(14, 37, 14, loaded ? ui::accent : ui::danger,
                loaded         ? "PISTOL READY"
                : config.melee ? "PISTOL EMPTY"
                               : "USE KNIFE",
                0, 94);
        b.rect(112, 12, 1, 28, ui::line);
        b.label(164, 25, 36, loaded ? ui::white : ui::danger, loaded ? "1 / 1" : "0 / 1");
        b.meter(216, loaded ? 1.0f : 0.0f, ui::accent, 1);
        return;
    }
    const bool grenades = net && net->rules().grenades && !net->fixed_loadout();
    b.label(14, grenades ? 17.0f : 26.0f, 19, reloading ? color : ui::white,
            reloading ? "RELOADING" : uppercase(config.name), 0.0f, 92);
    if (grenades) {
        const ImU32 icon = net->self_grenades() > 0 ? ui::white : ui::muted;
        b.rect(14, 29, 17, 16, net->self_cooking() ? ui::danger : icon);
        b.label(22.5f, 37, 14, ui::ink, "G");
        if (net->self_cooking()) {
            b.label(37, 37, 14, ui::danger, "COOKING", 0.0f, 70);
        } else {
            b.label(38, 37, 14, icon, std::to_string(net->self_grenades()));
            const auto kind = net->self_tactical();
            const ImU32 tactical = kind == GrenadeKind::Frag ? ui::muted : ui::accent;
            b.rect(50, 29, 17, 16, tactical);
            b.label(58.5f, 37, 14, ui::ink, "Q");
            b.label(72, 37, 13, tactical,
                    kind == GrenadeKind::Smoke   ? "SMOKE"
                    : kind == GrenadeKind::Flash ? "FLASH"
                                                 : "0",
                    0.0f, 36);
        }
    }
    b.rect(112, 12, 1, 28, ui::line);
    if (config.melee) {
        b.label(164, 26, 21, ui::muted, "MELEE");
        b.rect(14, 51, 188, 6, ui::line);
        return;
    }
    b.label(167, 25, 42, low ? color : ui::white, std::to_string(state.ammo), 1.0f, 48);
    b.label(172, 30, 19, ui::muted, std::format("/ {}", config.magazine_size), 0.0f, 33);
    if (reloading) {
        const float duration = std::max(config.reload_seconds, 0.001f);
        b.meter(216, 1.0f - state.reload_remaining_seconds / duration, color, 1);
    } else {
        b.meter(
            216,
            static_cast<float>(state.ammo) / static_cast<float>(std::max(config.magazine_size, 1)),
            color, std::clamp(config.magazine_size, 1, 40));
    }
}

std::string_view movement_label(const PlayerState& player) {
    if (player.tech.mantle_ticks > 0) {
        return "MANTLE";
    }
    if (player.tech.slide_ticks > 0) {
        return "SLIDE";
    }
    if (player.crouching) {
        return "CROUCH";
    }
    return player.sprinting ? "SPRINT" : "";
}

void draw_slots(const Block& b, const Arsenal& arsenal, std::uint8_t slot, float screen_width,
                std::string_view movement, const NetClient* net) {
    const bool ladder = net && net->match_mode() == MatchMode::GunGame;
    const bool numbers_only = screen_width < kStackSlotsBelow + kMaxWeapons * (88.0f - 32.0f);
    const float width = numbers_only ? 32.0f : 88.0f;
    const float start = -0.5f * width * static_cast<float>(arsenal.size());
    for (std::size_t i = 0; i < arsenal.size(); ++i) {
        const float x = start + static_cast<float>(i) * width + 1;
        const auto weapon = ladder ? kGunLadder[i] : static_cast<std::uint8_t>(i);
        const bool owned = !net || net->owns_slot(weapon);
        const bool active = owned && weapon == slot;
        constexpr auto unavailable = IM_COL32(107, 119, 133, 255);
        b.rect(x, 0, width - 2, 30, active ? ui::accent : ui::panel);
        b.label(x + 15, 15, 17,
                !owned   ? unavailable
                : active ? ui::ink
                         : ui::white,
                std::to_string(i + 1));
        if (!numbers_only) {
            b.label(x + 27, 15, 15,
                    !owned   ? unavailable
                    : active ? ui::ink
                             : ui::muted,
                    uppercase(arsenal.at(weapon).name), 0.0f, width - 34);
        }
    }
    if (!movement.empty()) {
        const bool stacked = screen_width < kStackSlotsBelow;
        const float x = stacked ? start - 43 : 0;
        const float y = stacked ? 15.0f : -15.0f;
        b.rect(x - 39, y - 12, 78, 24, ui::panel);
        b.label(x, y, 15, ui::accent, movement);
    }
}

void draw_practice(const Block& b, int targets, int falls) {
    b.rect(-147, 0, 294, 38, ui::panel);
    b.rect(-147, 0, 4, 38, ui::accent);
    b.label(-92, 19, 19, ui::accent, "PRACTICE");
    b.rect(-39, 9, 1, 20, ui::line);
    b.label(16, 19, 17, ui::white, std::format("{} TARGETS", targets), 0.5f, 96);
    b.label(103, 19, 17, ui::muted, std::format("{} FALLS", falls), 0.5f, 72);
}

std::uint16_t score_target(const NetClient& net) {
    return net.rules().score_limit ? net.rules().score_limit
                                   : default_score_limit(net.match_mode());
}

std::string mode_label(const NetClient& net) {
    const auto mode = net.match_mode();
    if (mode == MatchMode::Ctf || mode == MatchMode::Domination ||
        ((mode == MatchMode::Tdm || mode == MatchMode::Ffa) && net.rules().score_limit)) {
        const auto name = mode == MatchMode::Ctf          ? "CTF"
                          : mode == MatchMode::Domination ? "DOM"
                          : mode == MatchMode::Tdm        ? "TDM"
                                                          : "FFA";
        return std::format("{}  /  FIRST TO {}", name, score_target(net));
    }
    return std::string(mode_display(mode).heading);
}

// The other seat in a duel. Empty until somebody has taken it.
std::optional<std::string> duel_opponent(const NetClient& net) {
    for (const auto& [id, player] : net.players())
        if (id != net.my_id() && player.team != net.my_team())
            return duel_ui::upper(player.name);
    return std::nullopt;
}

void draw_duel_banner(const NetClient& net, float s) {
    const auto banner =
        duel_ui::banner(net.round(), net.my_team(), duel_opponent(net).has_value(), net.rules());
    if (banner.title.empty())
        return;
    const auto screen = ImGui::GetIO().DisplaySize;
    const Block c{ImGui::GetBackgroundDrawList(), {screen.x / 2, screen.y * 0.3f}, s};
    c.rect(-190, 0, 380, 92, ui::panel);
    c.rect(-190, 0, 380, 4, banner.good ? ui::accent : ui::danger);
    c.label(0, 34, 30, banner.good ? ui::accent : ui::danger, banner.title, 0.5f, 360);
    c.label(0, 70, 22, ui::white, banner.detail, 0.5f, 360);
}

void draw_score(const Block& b, const NetClient& net) {
    const auto seconds = net.match_seconds();
    b.rect(-174, 0, 348, 50, ui::panel);
    const bool ladder = net.match_mode() == MatchMode::GunGame;
    if (net.match_mode() == MatchMode::Oitc) {
        b.label(0, 16, 21, ui::white, "ONE IN THE", 0.5f, 112);
        b.label(0, 36, 21, ui::white, "CHAMBER", 0.5f, 112);
    } else if (ladder) {
        b.label(0, 16, 22, ui::white, mode_label(net), 0.5f, 112);
        b.label(0, 38, 14, ui::muted, std::format("RUNG  /  {}", kGunLadder.size()));
    } else {
        b.label(0, 16, 29, seconds <= 10 ? ui::danger : ui::white,
                std::format("{:02}:{:02}", seconds / 60, seconds % 60), 0.5f, 112);
        b.label(0, 38, 14, ui::muted, mode_label(net), 0.5f, 112);
    }

    const auto side = [&](float direction, std::string_view name, std::uint16_t score,
                          ImU32 color) {
        b.rect(direction * 172 - 2, 0, 4, 50, color);
        b.rect(direction * 61, 10, 1, 30, ui::line);
        if (party_mode(net.match_mode())) {
            b.label(direction * 115, 13, 15, color, name, 0.5f, 96);
            b.label(direction * 115, 35, 26, ui::white, std::to_string(score));
            return;
        }
        b.label(direction * 138, 25, 17, color, name, 0.5f, 54);
        b.label(direction * 86, 25, 30, ui::white, std::to_string(score), 0.5f, 43);
    };
    if (net.match_mode() == MatchMode::Duel) {
        const auto mine = net.my_team();
        side(-1, "YOU", net.team_score(mine), ui::accent);
        side(1, duel_opponent(net).value_or("OPPONENT"), net.team_score(other_team(mine)),
             ui::white);
        b.rect(-174, 52, 348, 25, ui::panel);
        b.label(0, 64, 15, ui::muted, duel_ui::round_line(net.round(), net.rules()), 0.5f, 328);
    } else if (net.match_mode() == MatchMode::Oitc) {
        const auto lives = net.chamber_lives(net.my_id());
        side(-1, "YOUR LIVES", lives, lives <= 1 ? ui::danger : ui::accent);
        side(1, "PLAYERS LEFT", net.chamber_contenders(), ui::white);
        b.rect(-174, 52, 348, 25, ui::panel);
        b.label(
            0, 64, 15, ui::muted,
            lives ? "PISTOL KILLS IN ONE HIT   /   +1 ROUND PER KILL" : "WAITING FOR NEXT MATCH",
            0.5f, 328);
    } else if (net.match_mode() == MatchMode::Infected) {
        side(-1, infected_side(Team::A), net.team_score(Team::A), tint(accent(Team::A)));
        side(1, infected_side(Team::B), net.team_score(Team::B), tint(accent(Team::B)));
        const bool last = net.team_score(Team::A) == 1;
        const auto goal =
            net.infected() ? (last ? "HUNT THE LAST SURVIVOR" : "INFECTED   /   HUNT THE SURVIVORS")
                           : (last ? "LAST SURVIVOR   /   REVEALED EVERY 10s"
                                   : "SURVIVOR   /   STAY ALIVE UNTIL TIME RUNS OUT");
        b.rect(-174, 52, 348, 25, tint(accent(net.my_team())));
        b.label(0, 64, 15, ui::ink, goal, 0.5f, 328);
    } else if (free_for_all(net.match_mode())) {
        const auto score = [&](std::uint8_t id, NetClient::Scores row) {
            return ladder ? live_objective_score(net.match_mode(), net.objectives(), id)
                          : row.kills;
        };
        std::uint16_t best = 0;
        for (const auto& [id, row] : net.scores())
            best = std::max(best, score(id, row));
        side(-1, "YOU", score(net.my_id(), local_scores(net)), ui::accent);
        side(1, "BEST", best, ui::white);
    } else {
        for (const Team team : {Team::A, Team::B}) {
            const auto name = team == net.my_team() ? std::format("YOU ({})", team_name(team))
                                                    : std::format("TEAM {}", team_name(team));
            side(team == Team::A ? -1.0f : 1.0f, name, net.team_score(team), tint(accent(team)));
        }
    }
}

struct Markers {
    struct Tag {
        float x, y, half;
    };
    std::array<Tag, kMaxTags> placed{};
    std::size_t count = 0;

    void add(const eng::Camera& camera, const glm::vec3& anchor, std::string_view label,
             const glm::vec3& color, ImU32 text_color = 0, std::uint8_t emblem = 0);
};

void Markers::add(const eng::Camera& camera, const glm::vec3& anchor, std::string_view label,
                  const glm::vec3& color, ImU32 text_color, std::uint8_t emblem) {
    const glm::vec4 clip = camera.view_projection() * glm::vec4(anchor, 1.0f);
    if (clip.w <= 0.0f || std::abs(clip.x) > clip.w || std::abs(clip.y) > clip.w) {
        return;
    }
    const auto display = ImGui::GetIO().DisplaySize;
    const float s = hud_scale();
    if (s <= 0.0f || display.y <= 0) {
        return;
    }
    const float x = display.x * 0.5f * (1.0f + clip.x / clip.w);
    const float y = display.y * 0.5f * (1.0f - clip.y / clip.w);
    const float inset = emblem ? 10 * s : 0.0f;
    const float half =
        std::min(ui::measure(15 * s, label, true).x * 0.5f + 10 * s + inset, display.x * 0.5f);
    const float cx = std::clamp(x, half, display.x - half);
    // A view down a lane can put all three markers in the same spot. Find
    // the nearest free row without moving the arrow away from its bearing.
    const bool near_header = std::abs(cx - display.x / 2) < half + 176 * s;
    const float top = near_header ? 130 * s : 12 * s;
    float cy = std::max(top, y - 19 * s);
    bool fits = false;
    for (const float offset : {0.0f, -33.0f, 33.0f, -66.0f, 66.0f, -99.0f, 99.0f}) {
        const float candidate = cy + offset * s;
        if (candidate < top || candidate > display.y - 18 * s) {
            continue;
        }
        if (std::abs(cx - display.x / 2) < half + 22 * s &&
            std::abs(candidate - display.y / 2) < 40 * s) {
            continue;  // leave the reticle clear
        }
        const auto overlaps = [&](const Tag& other) {
            return std::abs(cx - other.x) < half + other.half + 2 * s &&
                   std::abs(candidate - other.y) < 32 * s;
        };
        if (std::none_of(placed.begin(), placed.begin() + static_cast<std::ptrdiff_t>(count),
                         overlaps)) {
            cy = candidate;
            fits = true;
            break;
        }
    }
    // A pile of dog tags may run out of space around one bearing. Keep the
    // reticle clear and let the world models show any remaining tags.
    if (!fits)
        return;
    if (count < placed.size()) {
        placed[count++] = {cx, cy, half};
    }
    auto* draw = ImGui::GetBackgroundDrawList();
    draw->AddRectFilled({cx - half, cy - 12 * s}, {cx + half, cy + 12 * s}, ui::panel);
    draw->AddTriangleFilled({x - 5 * s, cy + 12 * s}, {x + 5 * s, cy + 12 * s}, {x, cy + 18 * s},
                            tint(color));
    if (emblem)
        ui::draw_cosmetic_art(draw, {cx - half + 18 * s, cy}, 16 * s, CosmeticKind::Emblem, emblem,
                              text_color);
    ui::text(draw, {cx + inset, cy}, 15 * s, text_color ? text_color : tint(color), label,
             {0.5f, 0.5f}, true);
}

void draw_flags(const Block& b, const NetClient& net, const eng::Camera& camera, double render_tick,
                const ObjectiveLayout& layout) {
    Markers markers;
    const auto& flags = net.objectives().flags;
    for (std::size_t i = 0; i < flags.size(); ++i) {
        const auto team = static_cast<Team>(i);
        const auto& flag = flags[i];
        const glm::vec3 color = accent(team);
        std::string status = "HOME";
        glm::vec3 position = flag.position;
        bool show_marker = true;
        if (flag.status == FlagStatus::Dropped) {
            status = std::format("DOWN {}s", (flag.return_ticks + 59) / 60);
        } else if (flag.status == FlagStatus::Carried) {
            status = flag.carrier == net.my_id() ? "YOU" : "CARRIED";
            // The carrier is rendered a few ticks behind the raw snapshot.
            // Keep the public CARRIED status when fog hides the carrier.
            // Neither a stale sample nor the masked origin is a valid marker.
            const auto it = net.players().find(flag.carrier);
            show_marker = it != net.players().end() && it->second.seen_in_snapshot;
            if (show_marker) {
                if (const auto sample = it->second.history.sample(render_tick)) {
                    position = sample->position;
                }
            }
        }
        const float x = i == 0 ? -174.0f : 1.0f;
        b.rect(x, 52, 173, 24, ui::panel);
        b.label(x + 86, 64, 15, tint(color), std::format("FLAG {}   {}", team_name(team), status));
        if (flag.carrier == net.my_id()) {
            continue;
        }
        constexpr glm::vec3 lift{0.0f, 2.3f, 0.0f};
        if (show_marker) {
            const auto label = std::format("FLAG {}   {}   {:.0f}m", team_name(team), status,
                                           glm::distance(position, camera.position));
            markers.add(camera, position + lift, label, color);
        }
        if (team == net.my_team() && flag.status != FlagStatus::Home) {
            markers.add(camera, layout.bases[i] + lift, "YOUR BASE", color);
        }
    }
    const auto own = static_cast<std::size_t>(net.my_team());
    if (flags[1 - own].carrier == net.my_id()) {
        b.rect(-174, 78, 348, 24, ui::accent);
        b.label(0, 90, 15, ui::ink,
                flags[own].status == FlagStatus::Home ? "CARRYING FLAG   /   RETURN TO BASE"
                                                      : "CARRYING FLAG   /   RECOVER YOUR FLAG");
    }
}

void draw_points(const Block& b, const NetClient& net, const eng::Camera& camera) {
    Markers markers;
    const auto& points = net.objectives().points;
    for (std::size_t i = 0; i < points.size(); ++i) {
        const auto& point = points[i];
        const bool neutral = point.owner == kNoPlayer;
        const auto owner = static_cast<Team>(point.owner);
        const glm::vec3 color = neutral ? kNeutral : accent(owner);
        const char name = "ABC"[i];
        const float x = static_cast<float>(i) * 117 - 174;
        b.rect(x, 52, 114, 26, ui::panel);
        b.rect(x, 52, 26, 26, tint(color));
        b.label(x + 13, 65, 17, ui::ink, std::string_view(&name, 1));
        std::string status = neutral ? "NEUTRAL" : std::format("TEAM {}", team_name(owner));
        if (point.contested) {
            status = "CONTESTED";
        } else if (point.capturing != kNoPlayer) {
            const auto side = static_cast<Team>(point.capturing);
            status = std::format("TEAM {}  {}%", team_name(side),
                                 point.progress * 100 / kPointCaptureTicks);
            const float progress = static_cast<float>(point.progress) / kPointCaptureTicks;
            b.rect(x + 26, 75, 88 * progress, 3, tint(accent(side)));
        }
        b.label(x + 70, 65, 14, point.contested ? ui::accent : ui::white, status, 0.5f, 78);
        if (!neutral && (point.contested || point.capturing != kNoPlayer)) {
            status = std::format("[{}]   {}", team_name(owner), status);
        }
        const auto label = std::format("{}   {}   {:.0f}m", name, status,
                                       glm::distance(point.position, camera.position));
        markers.add(camera, point.position + glm::vec3{0.0f, 2.3f, 0.0f}, label, color);
    }
}

void draw_ladder(const Block& b, const NetClient& net) {
    const auto next = static_cast<std::size_t>(net.objectives().rungs[net.my_id()]) + 1;
    const bool final = next == kGunLadder.size();
    b.rect(-174, 52, 348, 25, final ? ui::accent : ui::panel);
    if (final) {
        b.label(0, 64, 16, ui::ink, "FINAL RUNG   /   KNIFE KILL TO WIN");
    } else {
        b.label(0, 64, 15, ui::white,
                std::format("NEXT   {}    /    FINISH WITH A KNIFE KILL",
                            uppercase(kWeaponNames[kGunLadder[next]])),
                0.5f, 326);
    }
    const float width = 348.0f / static_cast<float>(kGunLadder.size());
    for (std::size_t i = 0; i < kGunLadder.size(); ++i)
        b.rect(-174 + width * static_cast<float>(i), 78, width - 1, 4,
               i < next ? ui::accent : ui::panel);
}

void draw_tags(const Block& b, const NetClient& net, const eng::Camera& camera) {
    Markers markers;
    int confirms = 0;
    int denials = 0;
    for (const auto& tag : net.objectives().tags) {
        const bool deny = tag.team == net.my_team();
        if (deny)
            ++denials;
        else
            ++confirms;
        const auto label =
            std::format("{}   {:.0f}m   {}s", deny ? "DENY" : "CONFIRM",
                        glm::distance(tag.position, camera.position), (tag.ticks + 59) / 60);
        markers.add(camera, tag.position + glm::vec3{0, 1.35f, 0}, label, accent(tag.team));
    }
    b.rect(-174, 52, 348, 26, ui::panel);
    b.label(-115, 65, 15, tint(accent(other_team(net.my_team()))),
            std::format("CONFIRM   {}", confirms));
    b.label(0, 65, 14, ui::white, std::format("FIRST TO {}", score_target(net)));
    b.label(115, 65, 15, tint(accent(net.my_team())), std::format("DENY   {}", denials));
}

void draw_hardpoint(const Block& b, const NetClient& net, const eng::Camera& camera) {
    const auto& state = net.objectives();
    const auto& hill = state.hill;
    const auto owner = static_cast<Team>(hill.owner);
    const bool empty = hill.owner == kNoPlayer;
    const auto color = empty ? kNeutral : accent(owner);
    const auto status = hill.contested ? "CONTESTED"
                        : empty        ? "NEUTRAL"
                                       : std::format("TEAM {} HOLDS", team_name(owner));
    const int seconds = (state.hill_ticks + 59) / 60;
    const bool warning = state.hill_ticks <= kHillWarningTicks;
    b.rect(-174, 52, 348, 28, ui::panel);
    b.label(-116, 66, 15, warning ? ui::accent : ui::white,
            std::format("HILL {}   {}s", state.hill_index + 1, seconds));
    b.label(0, 66, 15, tint(color), status, 0.5f, 112);
    b.label(116, 66, 14, ui::white, std::format("FIRST TO {}", score_target(net)));
    b.rect(-174, 80, 348 * (static_cast<float>(state.hill_ticks) / kHillTicks), 3,
           warning ? ui::accent : tint(color));
    Markers markers;
    constexpr glm::vec3 lift{0, 2.3f, 0};
    const auto action = hill.contested           ? "CONTESTED"
                        : empty                  ? "TAKE"
                        : owner == net.my_team() ? "DEFEND"
                                                 : "ATTACK";
    markers.add(camera, hill.position + lift,
                std::format("{}   HILL {}   {:.0f}m", action, state.hill_index + 1,
                            glm::distance(hill.position, camera.position)),
                color);
    if (warning) {
        b.rect(-174, 85, 348, 22, ui::accent);
        b.label(0, 96, 15, ui::ink, std::format("HILL MOVES IN {}s", seconds));
        markers.add(camera, state.next_hill + lift,
                    std::format("NEXT   {:.0f}m", glm::distance(state.next_hill, camera.position)),
                    kNeutral);
    }
}

bool draw_edge_arrow(const glm::vec4& clip, const glm::vec3& color) {
    const auto screen = ImGui::GetIO().DisplaySize;
    const float s = std::min(hud_scale(), screen.y / 360.0f);
    const auto arrow = ping_arrow(clip, {screen.x, screen.y}, 10 * s);
    if (!arrow || s <= 0.0f)
        return false;
    const auto dir = arrow->direction;
    const glm::vec2 side{-dir.y, dir.x};
    const auto at = [&](float back, float across) {
        const auto p = arrow->tip + (side * across - dir * back) * s;
        return ImVec2{p.x, p.y};
    };
    auto* draw = ImGui::GetBackgroundDrawList();
    draw->AddTriangleFilled(at(-3, 0), at(18, 12), at(18, -12), ui::ink);
    draw->AddTriangleFilled(at(1, 0), at(16, 8), at(16, -8), tint(color));
    return true;
}

}  // namespace

void draw_world_label(const eng::Camera& camera, const glm::vec3& anchor, std::string_view label,
                      const glm::vec3& color) {
    Markers{}.add(camera, anchor, label, color);
}

void draw_ping_markers(const eng::Camera& camera, const PingMarkers& pings) {
    if (pings.active().empty())
        return;
    const auto projection = camera.view_projection();
    Markers labels;
    for (const auto& marker : pings.active()) {
        const auto& ping = marker.ping;
        // Reserve red for a sighting confirmed by the server. A manually
        // chosen "Enemy here" over empty ground is an ordinary warning.
        const glm::vec3 color = ping.kind == PingKind::Enemy ? glm::vec3{1.0f, 0.42f, 0.36f}
                                                             : glm::vec3{1.0f, 0.81f, 0.27f};
        const auto clip = projection * glm::vec4(ping.position, 1.0f);
        if (!draw_edge_arrow(clip, color)) {
            const auto label = std::format("{}   {:.0f}m", ping_label(ping.callout, ping.kind),
                                           glm::distance(camera.position, ping.position));
            labels.add(camera, ping.position, label, color);
        }
    }
}

void draw_nameplates(const NetClient& net, const eng::Camera& camera,
                     const eng::PhysicsWorld& world, double render_tick, std::uint8_t watching) {
    // A snapshot can include teammates, radar contacts or a recently visible
    // enemy. Only put a label above a head the camera can actually see.
    Markers markers;
    for (const auto& [id, player] : net.players()) {
        if (id == net.my_id() || id == watching || !player.seen_in_snapshot)
            continue;
        // A downed ally is a rescue objective. Mark their actual position
        // even after the cosmetic ragdoll has moved or faded away.
        if (net.downed(id) && net.same_team(id)) {
            constexpr glm::vec3 aid{0.4f, 1.0f, 0.8f};
            const auto anchor = player.position + glm::vec3{0, 1, 0};
            if (!draw_edge_arrow(camera.view_projection() * glm::vec4(anchor, 1.0f), aid)) {
                const auto seconds = (net.survival().bleed_ticks[id] + 59) / 60;
                markers.add(camera, anchor,
                            std::format("+   {}   /   {}s   /   {:.0f}m", player.name, seconds,
                                        glm::distance(camera.position, anchor)),
                            aid);
            }
            continue;
        }
        const bool talking = net.talking(id);
        if (!net.spectator() && !player.xp && !talking && !net.boss(id))
            continue;
        const auto pose = player.history.sample(render_tick);
        if (!pose || !(pose->flags & kFlagAlive))
            continue;
        const auto head =
            pose->position + glm::vec3{0, (pose->flags & kFlagCrouching) ? 1.05f : 1.65f, 0};
        const auto offset = head - camera.position;
        const auto distance = glm::length(offset);
        if (distance < 0.01f || world.raycast(camera.position, offset / distance, distance) ||
            smoke_blocks(net.smoke_clouds(), camera.position, head, net.server_tick()))
            continue;
        if (net.boss(id)) {
            markers.add(camera, head + glm::vec3{0, 0.4f, 0},
                        std::format("BOSS   /   {} HP   {} ARMOR", player.health, player.armor),
                        {1.0f, 0.58f, 0.2f});
            continue;
        }
        const auto label =
            player.xp ? std::format("LV {}   {}", player.level(), player.name) : player.name;
        markers.add(camera, head + glm::vec3{0, 0.4f, 0}, talking ? "TALKING   " + label : label,
                    match_player_color(net, id), ui::name_card_color(player.level()),
                    player.equipped.emblem);
    }
}

void draw_match_hud(const NetClient& net, const eng::Camera& camera, double render_tick,
                    const ObjectiveLayout& layout) {
    const float s = hud_scale();
    if (s <= 0.0f || ImGui::GetIO().DisplaySize.y <= 0.0f) {
        return;
    }
    const Block b{ImGui::GetBackgroundDrawList(), {ImGui::GetIO().DisplaySize.x / 2, 13 * s}, s};
    if (net.match_phase() == MatchPhase::Warmup) {
        b.rect(-174, 0, 348, 50, ui::panel);
        b.rect(-174, 0, 4, 50, ui::accent);
        b.label(-117, 25, 22, ui::accent, "WARMUP");
        const auto& state = net.competition();
        if (veto_in_progress(state.stage)) {
            b.label(45, 16, 21, ui::white, competition_ui::turn(state));
            b.label(
                45, 37, 14, ui::muted,
                state.turn == net.my_team() ? "ESC / SESSION TO CHOOSE" : "OTHER TEAM CHOOSING");
            return;
        }
        if (net.room_settings().ready_up) {
            b.label(45, 16, 21, ui::white, competition_ui::ready_count(net));
            b.label(45, 37, 14, ui::muted,
                    competition_ui::ready(net, net.my_id()) ? "YOU ARE READY"
                                                            : "ESC / SESSION TO READY UP");
            return;
        }
        b.label(45, 16, 21, ui::white,
                net.match_seconds() == 0 ? "WAITING FOR PLAYERS"
                                         : std::format("STARTING IN {}s", net.match_seconds()));
        b.label(45, 37, 14, ui::muted, "SCORES RESET AT START");
        return;
    }
    // Map changes and snapshots can arrive on different channels.
    if (net.match_phase() == MatchPhase::Playing && net.match_mode() == net.objectives().mode) {
        if (net.match_mode() == MatchMode::Ctf) {
            draw_flags(b, net, camera, render_tick, layout);
        } else if (net.match_mode() == MatchMode::Domination) {
            draw_points(b, net, camera);
        } else if (net.match_mode() == MatchMode::GunGame) {
            draw_ladder(b, net);
        } else if (net.match_mode() == MatchMode::KillConfirmed) {
            draw_tags(b, net, camera);
        } else if (net.match_mode() == MatchMode::Hardpoint) {
            draw_hardpoint(b, net, camera);
        }
    }
    draw_score(b, net);
    if (net.match_phase() == MatchPhase::Playing && net.match_mode() == MatchMode::Duel)
        draw_duel_banner(net, s);
}

void draw_player_hud(const PlayerState& player, const Loadout& loadout, const Arsenal& arsenal,
                     const NetClient* net, int practice_kills, int practice_deaths, bool tutorial) {
    const auto display = ImGui::GetIO().DisplaySize;
    const float s = hud_scale();
    if (s <= 0.0f || display.y <= 0.0f) {
        return;
    }
    auto* draw = ImGui::GetBackgroundDrawList();
    const float cx = display.x * 0.5f;
    const float w = display.x / s;
    const float bottom = display.y - 22 * s;
    const float y = bottom - 68 * s;
    if (!net && !tutorial) {
        draw_practice({draw, {cx, 13 * s}, s}, practice_kills, practice_deaths);
    }
    draw_health({draw, {22 * s, y}, s}, net);
    draw_inventory({draw, {display.x - 238 * s, y}, s},
                   effective_weapon(loadout, arsenal, loadout.slot), loadout, net);
    const float slots_y = w < kStackSlotsBelow ? y - 34 * s : bottom - 30 * s;
    draw_slots({draw, {cx, slots_y}, s}, arsenal, loadout.slot, w, movement_label(player), net);
}

}  // namespace game
