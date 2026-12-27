#include "game/client/match_panels.h"

#include <imgui.h>

#include <algorithm>
#include <array>
#include <cfloat>
#include <cstddef>
#include <cstdint>
#include <format>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "game/client/challenge_feed.h"
#include "game/client/challenge_ui.h"
#include "game/client/competition_hud.h"
#include "game/client/cosmetic_art.h"
#include "game/client/hud_bindings.h"
#include "game/client/hud_layout.h"
#include "game/client/match_hud.h"
#include "game/client/mode_display.h"
#include "game/client/net_client.h"
#include "game/client/results.h"
#include "game/client/scoreboard.h"
#include "game/client/search_hud.h"
#include "game/client/streak_hud.h"
#include "game/client/ui.h"
#include "game/client/weapon_controls.h"
#include "game/client/zombies_hud.h"
#include "game/shared/challenges.h"
#include "game/shared/cosmetics.h"
#include "game/shared/objectives.h"
#include "game/shared/party.h"
#include "game/shared/player_color.h"
#include "game/shared/profile.h"
#include "game/shared/series.h"

namespace game {

glm::vec3 match_player_color(const NetClient& net, std::uint8_t id) {
    if (!free_for_all(net.match_mode())) {
        if (const auto it = net.players().find(id); it != net.players().end()) {
            return ui::team_tint(it->second.team);
        }
    }
    return player_color(id);
}

namespace {

ImU32 fade(ImU32 color, float opacity) {
    auto rgba = ImGui::ColorConvertU32ToFloat4(color);
    rgba.w *= opacity;
    return ImGui::ColorConvertFloat4ToU32(rgba);
}

// Colours match the bodies in the arena. Some are deliberately dark, so
// pair them with a light edge and keep the actual name high contrast.
void chip(ImDrawList* draw, ImVec2 center, float s, const glm::vec3& color, float alpha = 1.0f) {
    const ImVec2 a{center.x - 4 * s, center.y - 6 * s};
    const ImVec2 b{center.x + 4 * s, center.y + 6 * s};
    draw->AddRectFilled(a, b, ImGui::ColorConvertFloat4ToU32({color.r, color.g, color.b, alpha}));
    draw->AddRect(a, b, fade(ui::white, 0.35f * alpha));
}

// Widths vary substantially even within the 16-byte player name limit.
void cell(ImDrawList* draw, ImVec2 pos, float width, float size, ImU32 color, std::string_view text,
          bool right = false, bool bold = false) {
    const float actual = ui::measure(size, text, bold).x;
    if (actual > width) {
        size *= width / actual;
    }
    ui::text(draw, pos, size, color, text, {right ? 1.0f : 0.0f, 0.5f}, bold);
}

using Row = std::pair<std::uint8_t, NetClient::Scores>;

void draw_name_card(ImDrawList* draw, ImVec2 pos, float width, float s, NameCard card,
                    std::string_view name, bool mine) {
    const auto level = card.level;
    if (level != 0) {
        draw->AddRectFilled({pos.x, pos.y - 10 * s}, {pos.x + 38 * s, pos.y + 10 * s},
                            ui::name_card_color(level), 2 * s);
        ui::text(draw, {pos.x + 19 * s, pos.y}, 14 * s, ui::ink, std::format("LV {}", level),
                 {0.5f, 0.5f}, true);
        pos.x += 45 * s;
        width -= 45 * s;
    }
    // Keep a long name legible in the narrower end-of-match results. Two
    // small labels share one column only when a player has both distinctions.
    const bool ranked = card.tier != RankTier::Unranked;
    const bool stack = ranked && card.badge && width < 210 * s;
    if (ranked) {
        cell(draw, {pos.x, pos.y - (stack ? 5.5f : 0.0f) * s}, 52 * s, (stack ? 12.0f : 14.0f) * s,
             ui::accent, rank_name(card.tier), false, true);
        if (!stack) {
            pos.x += 58 * s;
            width -= 58 * s;
        }
    }
    if (card.badge) {
        cell(draw, {pos.x, pos.y + (stack ? 5.5f : 0.0f) * s}, 52 * s, (stack ? 12.0f : 14.0f) * s,
             kTitleColor, badge_name(card.badge), false, true);
        pos.x += 58 * s;
        width -= 58 * s;
    }
    if (card.emblem) {
        ui::draw_cosmetic_art(draw, {pos.x + 9 * s, pos.y}, 18 * s, CosmeticKind::Emblem,
                              card.emblem, mine ? ui::accent : ui::white);
        pos.x += 23 * s;
        width -= 23 * s;
    }
    cell(draw, pos, width, 18 * s, mine ? ui::accent : ui::white, name, false, level != 0);
}

void draw_progress(ImDrawList* draw, ImVec2 center, float s, const NetClient& net) {
    const auto it = net.players().find(net.my_id());
    if (it == net.players().end() || !it->second.xp)
        return;
    const auto level = it->second.level();
    const bool up = net.match_phase() == MatchPhase::Ended && net.level_up();
    const auto color = ui::name_card_color(level);
    auto text =
        std::format("{} {}   /   {} XP", up ? "LEVEL UP TO" : "LEVEL", level, *it->second.xp);
    if (net.match_mode() == MatchMode::Survival && it->second.best_wave)
        text += std::format("   /   BEST WAVE {}", it->second.best_wave);
    if (net.match_mode() == MatchMode::Zombies && it->second.best_round)
        text += std::format("   /   BEST ROUND {}", it->second.best_round);
    if (up) {
        const float half = ui::measure(16 * s, text, true).x * 0.5f + 10 * s;
        draw->AddRectFilled({center.x - half, center.y - 14 * s},
                            {center.x + half, center.y + 14 * s}, color, 2 * s);
    }
    ui::text(draw, center, 16 * s, up ? ui::ink : color, text, {0.5f, 0.5f}, true);
}

// A slot may have changed hands since the reliable summary was sent.
std::string_view zombie_result(const NetClient& net, const MatchSummaryMsg& summary) {
    const auto* mine = net.results().personal(summary, net.my_id(), net.player_name(net.my_id()));
    return zombies_ui::escape_result(summary, mine ? mine->id : kNoPlayer);
}

// Objective scores survive a player leaving. Only FFA uses individual kills.
std::string result_title(const NetClient& net, const std::vector<Row>& rows) {
    const auto& state = net.competition();
    if (state.pause_team != kNoPlayer)
        return competition_ui::pause_status(state);
    if (state.stage == SeriesStage::Playing || state.stage == SeriesStage::Finished)
        return std::format("SERIES   /   {}", competition_ui::score(state));
    if (net.match_phase() != MatchPhase::Ended) {
        return "SCOREBOARD";
    }
    if (net.match_mode() == MatchMode::Survival)
        return std::format("RUN OVER   /   WAVE {}", net.team_score(Team::A));
    if (net.match_mode() == MatchMode::Zombies)
        return std::format("{}   /   ROUND {}",
                           net.summary() ? zombie_result(net, *net.summary()) : "RUN OVER",
                           net.team_score(Team::A));
    // Wait for the server's winner. One survivor can beat fifteen infected,
    // and two Gun Game players can finish on the same rung.
    if (net.match_mode() == MatchMode::GunGame || party_mode(net.match_mode()))
        return "MATCH OVER";
    if (net.match_mode() == MatchMode::Ffa) {
        if (rows.empty() || rows.front().second.kills == 0 ||
            (rows.size() > 1 && rows[0].second.kills == rows[1].second.kills)) {
            return "DRAW";
        }
        return std::format("{} wins", net.player_name(rows.front().first));
    }
    const auto a = net.team_score(Team::A);
    const auto b = net.team_score(Team::B);
    if (a == b) {
        return "DRAW";
    }
    const Team winner = a > b ? Team::A : Team::B;
    return std::format("TEAM {} WINS", team_name(winner));
}

void draw_roster(ImDrawList* draw, ImVec2 origin, float width, float s, const NetClient& net,
                 const std::vector<Row>& rows, float row_height) {
    const bool ffa = free_for_all(net.match_mode());
    const float x = origin.x;
    const float right = x + width;
    const float kills = right - 90 * s;
    const auto stat = mode_display(net.match_mode()).stat;
    const float objective = kills - 64 * s;
    const bool zombies = net.match_mode() == MatchMode::Zombies;
    const float points = objective - 72 * s;
    const float voice = zombies ? points - 87 * s : objective - (stat.empty() ? 0.0f : 64.0f * s);
    const float deaths = right - 14 * s;
    float y = origin.y;
    for (const Team team : {net.my_team(), other_team(net.my_team())}) {
        // The horde has no seats: Zombies lists the players' team only.
        if (net.match_mode() == MatchMode::Zombies && team != Team::A)
            continue;
        const glm::vec3 rgb = ui::team_tint(team);
        const ImU32 tint =
            ffa ? ui::accent : ImGui::ColorConvertFloat4ToU32({rgb.r, rgb.g, rgb.b, 1});
        draw->AddRectFilled({x, y}, {right, y + 38 * s}, fade(tint, 0.13f));
        draw->AddRectFilled({x, y}, {x + 3 * s, y + 38 * s}, tint);
        const float mid = y + 19 * s;
        if (ffa) {
            ui::text(draw, {x + 14 * s, mid}, 19 * s, ui::white, "PLAYERS", {0, 0.5f}, true);
        } else if (net.match_mode() == MatchMode::Infected) {
            ui::text(draw, {x + 14 * s, mid}, 19 * s, ui::white, infected_side(team), {0, 0.5f},
                     true);
        } else if (net.match_mode() == MatchMode::Survival) {
            ui::text(draw, {x + 14 * s, mid}, 19 * s, ui::white,
                     team == Team::A ? "SURVIVORS" : "WAVE ENEMIES", {0, 0.5f}, true);
        } else if (net.match_mode() == MatchMode::Zombies) {
            ui::text(draw, {x + 14 * s, mid}, 19 * s, ui::white, "SURVIVORS", {0, 0.5f}, true);
            ui::text(draw, {x + 165 * s, mid}, 19 * s, ui::accent,
                     std::format("ROUND {}", net.team_score(Team::A)), {0, 0.5f}, true);
        } else {
            ui::text(draw, {x + 14 * s, mid}, 19 * s, ui::white,
                     std::format("TEAM {}", team_name(team)), {0, 0.5f}, true);
            ui::text(draw, {x + 105 * s, mid}, 26 * s, ui::white,
                     std::to_string(net.team_score(team)), {0, 0.5f}, true);
        }
        ui::text(draw, {voice, mid}, 14 * s, ui::muted, net.spectator() ? "WATCH" : "MUTE",
                 {1, 0.5f}, true);
        if (zombies)
            ui::text(draw, {points, mid}, 14 * s, search_ui::kGold, "POINTS", {1, 0.5f}, true);
        if (!stat.empty())
            ui::text(draw, {objective, mid}, 14 * s, ui::accent, stat, {1, 0.5f}, true);
        ui::text(draw, {kills, mid}, 14 * s, ui::muted, "KILLS", {1, 0.5f}, true);
        ui::text(draw, {deaths, mid}, 14 * s, ui::muted, "DEATHS", {1, 0.5f}, true);
        y += 38 * s;
        int rank = 0;
        for (const auto& [id, score] : rows) {
            const auto it = net.players().find(id);
            const Team side = it == net.players().end() ? Team::A : it->second.team;
            if (!ffa && side != team) {
                continue;
            }
            const bool mine = id == net.my_id();
            const float cy = y + row_height * 0.5f;
            ++rank;
            if (mine) {
                draw->AddRectFilled({x, y}, {right, y + row_height}, fade(ui::accent, 0.15f));
                draw->AddRectFilled({x, y}, {x + 3 * s, y + row_height}, ui::accent);
            } else if (rank % 2 == 1) {
                draw->AddRectFilled({x, y}, {right, y + row_height}, fade(ui::white, 0.045f));
            }
            ui::text(draw, {x + 20 * s, cy}, 14 * s, ui::muted, std::to_string(rank), {0.5f, 0.5f},
                     true);
            chip(draw, {x + 42 * s, cy}, s, match_player_color(net, id));
            // The rank changes on a kill. The shortcut follows the slot,
            // including bots and bosses that a spectator can watch.
            const bool muted = !net.spectator() && net.muted(id);
            const bool talking = !net.spectator() && !muted && net.talking(id);
            const bool bot = it != net.players().end() && it->second.bot;
            const auto badge = net.spectator() ? PlayerShortcut{id}.label()
                               : net.boss(id)  ? std::string("BOSS")
                               : mine          ? std::string("YOU")
                               : bot           ? std::string("BOT")
                               : net.match_phase() == MatchPhase::Ended
                                   ? std::string{}
                                   : PlayerShortcut{id}.label();
            ui::text(draw, {voice, cy}, 15 * s, mine ? ui::accent : ui::white, badge, {1, 0.5f},
                     true);
            const float status = voice - ui::measure(15 * s, badge, true).x - 8 * s;
            const bool ready_up = net.match_phase() == MatchPhase::Warmup &&
                                  net.room_settings().ready_up &&
                                  !veto_in_progress(net.competition().stage) && !bot;
            if (ready_up) {
                const bool ready = competition_ui::ready(net, id);
                cell(draw, {status, cy}, 55 * s, 15 * s, ready ? ui::accent : ui::muted,
                     ready ? "READY" : "WAITING", true, true);
            } else if (muted || talking) {
                cell(draw, {status, cy}, 55 * s, 15 * s, muted ? ui::danger : ui::accent,
                     muted ? "MUTED" : "TALKING", true, true);
            }
            const float space = status - x - (ready_up || muted || talking ? 122 : 58) * s;
            draw_name_card(draw, {x + 58 * s, cy}, space, s,
                           it == net.players().end() ? NameCard{} : it->second.name_card(),
                           net.player_name(id), mine);
            if (zombies && id < kMaxPlayers)
                cell(draw, {points, cy}, 78 * s, 19 * s, search_ui::kGold,
                     std::to_string(net.economy().points[id]), true, true);
            if (!stat.empty()) {
                const auto value =
                    live_objective_score(net.match_mode(), net.objectives(), id, score.deaths);
                const bool out = net.match_mode() == MatchMode::Oitc && !lives_left(score.deaths) &&
                                 net.match_phase() != MatchPhase::Warmup;
                ui::text(draw, {objective, cy}, 20 * s, out ? ui::danger : ui::accent,
                         out ? "OUT" : std::to_string(value), {1, 0.5f}, true);
            }
            ui::text(draw, {kills, cy}, 20 * s, ui::white, std::to_string(score.kills), {1, 0.5f},
                     true);
            ui::text(draw, {deaths, cy}, 20 * s, ui::white, std::to_string(score.deaths), {1, 0.5f},
                     true);
            y += row_height;
        }
        if (ffa) {
            break;
        }
        y += 12 * s;
    }
}

// The longest run and the earliest escape have opposite sort orders.
// Show them side by side without taking over the regular rating toggle.
void draw_zombie_records(ImDrawList* draw, ImVec2 origin, float width, float s,
                         const LeaderboardMsg& board, bool touch_scores) {
    const float column = (width - 10 * s) * 0.5f;
    const auto records = [&](float x, std::string_view title,
                             const std::vector<LeaderboardEntry>& rows) {
        const float right = x + column;
        draw->AddRectFilled({x, origin.y}, {right, origin.y + 38 * s}, fade(ui::white, 0.09f));
        cell(draw, {x + 10 * s, origin.y + 19 * s}, column - 78 * s, 18 * s, ui::white, title,
             false, true);
        cell(draw, {right - 10 * s, origin.y + 19 * s}, 58 * s, 14 * s, ui::accent, "ROUND", true,
             true);
        float y = origin.y + 38 * s;
        int rank = 0;
        for (const auto& entry : rows) {
            if (++rank % 2)
                draw->AddRectFilled({x, y}, {right, y + 29 * s}, fade(ui::white, 0.035f));
            const float cy = y + 14.5f * s;
            cell(draw, {x + 9 * s, cy}, 19 * s, 14 * s, ui::muted, std::to_string(rank));
            cell(draw, {x + 32 * s, cy}, column - 92 * s, 16 * s, ui::white, entry.name);
            cell(draw, {right - 10 * s, cy}, 42 * s, 16 * s, ui::accent,
                 std::to_string(entry.best_round), true, true);
            y += 29 * s;
        }
        if (rows.empty())
            cell(draw, {x + 10 * s, y + 15 * s}, column - 20 * s, 16 * s, ui::muted,
                 "No records yet.");
    };
    records(origin.x, "BEST RUNS", board.entries);
    records(origin.x + column + 10 * s, "EARLIEST ESCAPES", board.escapes);
    const float rows =
        std::max(1.0f, static_cast<float>(std::max(board.entries.size(), board.escapes.size())));
    const float foot = origin.y + (57 + 29 * rows) * s;
    cell(draw, {origin.x + 12 * s, foot}, width - 164 * s, 15 * s, ui::accent,
         touch_scores ? "Drag from Scores for rating" : "[L] Show rating", false, true);
    cell(draw, {origin.x + width - 12 * s, foot}, 136 * s, 14 * s, ui::muted, "Names may repeat.",
         true);
}

void draw_careers(ImDrawList* draw, ImVec2 origin, float width, float s, const NetClient& net,
                  bool rated, bool touch_scores) {
    const float x = origin.x;
    const float right = x + width;
    const bool survival = coop_mode(net.match_mode());
    const bool rounds = net.match_mode() == MatchMode::Zombies;
    if (rounds && !rated)
        return draw_zombie_records(draw, origin, width, s, net.leaderboard(), touch_scores);
    const float extra = right - 220 * s;
    const float kills = right - 153 * s;
    const float deaths = right - 84 * s;
    const float matches = right - 12 * s;
    const float mid = origin.y + 19 * s;
    draw->AddRectFilled(origin, {right, mid + 19 * s}, fade(ui::white, 0.09f));
    ui::text(draw, {x + 14 * s, mid}, 19 * s, ui::white,
             rated      ? "BY RATING"
             : survival ? "BEST RUNS"
                        : "ALL-TIME",
             {0, 0.5f}, true);
    if (rated || survival)
        ui::text(draw, {extra, mid}, 14 * s, ui::accent,
                 rated    ? "TIER"
                 : rounds ? "ROUND"
                          : "WAVE",
                 {1, 0.5f}, true);
    ui::text(draw, {kills, mid}, 14 * s, ui::muted, "KILLS", {1, 0.5f}, true);
    ui::text(draw, {deaths, mid}, 14 * s, ui::muted, "DEATHS", {1, 0.5f}, true);
    ui::text(draw, {matches, mid}, 14 * s, ui::muted, "MATCHES", {1, 0.5f}, true);
    float y = mid + 19 * s;
    int rank = 0;
    const auto& board = net.leaderboard();
    for (const auto& entry : rated ? board.rated : board.entries) {
        ++rank;
        if (rank % 2 == 1) {
            draw->AddRectFilled({x, y}, {right, y + 29 * s}, fade(ui::white, 0.035f));
        }
        const float cy = y + 14.5f * s;
        ui::text(draw, {x + 20 * s, cy}, 14 * s, ui::muted, std::to_string(rank), {0.5f, 0.5f},
                 true);
        cell(draw, {x + 40 * s, cy}, width - (rated || survival ? 328 : 261) * s, 16 * s, ui::white,
             entry.name);
        if (rated)
            cell(draw, {extra, cy}, 60 * s, 16 * s, ui::accent, rank_name(entry.tier), true, true);
        else if (survival)
            cell(draw, {extra, cy}, 60 * s, 16 * s, ui::accent,
                 std::to_string(rounds ? entry.best_round : entry.best_wave), true, true);
        cell(draw, {kills, cy}, 60 * s, 16 * s, ui::muted, std::to_string(entry.kills), true);
        cell(draw, {deaths, cy}, 60 * s, 16 * s, ui::muted, std::to_string(entry.deaths), true);
        cell(draw, {matches, cy}, 60 * s, 16 * s, ui::muted, std::to_string(entry.matches), true);
        y += 29 * s;
    }
    if (rank == 0) {
        cell(draw, {x + 12 * s, y + 15 * s}, width - 24 * s, 16 * s, ui::muted,
             rated ? "Ranks unlock after 10 rated matches." : "No completed runs yet.");
        y += 29 * s;
    }
    const auto hint = touch_scores ? (rated ? "Drag back to return" : "Drag from Scores for rating")
                      : !rated     ? "[L] Show rating"
                      : rounds     ? "[L] Show rounds"
                      : survival   ? "[L] Show waves"
                                   : "[L] Show kills";
    cell(draw, {x + 12 * s, y + 19 * s}, width - 164 * s, 15 * s, ui::accent, hint, false, true);
    cell(draw, {right - 12 * s, y + 19 * s}, 136 * s, 14 * s, ui::muted, "Names may repeat.", true);
}

// The rows and awards belong to the finished match. A player may have
// disconnected or a different player may already be using the same slot.
void draw_summary(ImDrawList* draw, const NetClient& net, const MatchSummaryMsg& summary,
                  const HudBindings& hints) {
    const auto display = ImGui::GetIO().DisplaySize;
    const auto& state = net.competition();
    const bool finished = state.stage == SeriesStage::Finished;
    const bool series = finished || state.stage == SeriesStage::Playing;
    const auto layout = results_layout(display.x, display.y, ui::scale(), summary.rows.size(),
                                       net.spectator(), series);
    const auto [x, y, s, height, vote, row_height, row_top] = layout;
    const auto& progress = net.results();
    const auto* personal = progress.personal(summary, net.my_id(), net.player_name(net.my_id()));
    const auto at = [&](float u, float v) { return ImVec2{x + u * s, y + v * s}; };
    const auto rect = [&](float u, float v, float w, float h, ImU32 color) {
        draw->AddRectFilled(at(u, v), at(u + w, v + h), color);
    };
    const auto label = [&](float u, float v, float width, float size, ImU32 color,
                           std::string_view value, bool right = false) {
        cell(draw, at(u, v), width * s, size * s, color, value, right, true);
    };
    const auto find_row = [&](std::uint8_t id) -> const MatchRow* {
        for (const auto& row : summary.rows) {
            if (row.id == id) {
                return &row;
            }
        }
        return nullptr;
    };
    const auto accuracy = [](const MatchRow& row) {
        return row.shots == 0 ? std::string("-")
                              : std::format("{:.1f}%", 100.0 * row.hits / row.shots);
    };
    const bool ffa = free_for_all(net.match_mode());
    std::string result = "DRAW";
    const bool survival = coop_mode(net.match_mode());
    const bool infected = net.match_mode() == MatchMode::Infected;
    const bool chamber = net.match_mode() == MatchMode::Oitc;
    if (survival) {
        result = net.match_mode() == MatchMode::Zombies ? zombie_result(net, summary) : "RUN OVER";
    } else if (summary.winner != kNoPlayer) {
        if (!ffa && summary.winner <= static_cast<std::uint8_t>(Team::B)) {
            const auto team = static_cast<Team>(summary.winner);
            result = infected ? std::format("{} WIN", infected_side(team))
                              : std::format("TEAM {} WINS", team_name(team));
        } else if (const auto* winner = find_row(summary.winner); ffa && winner) {
            result = std::format("{} wins", winner->name);
        }
    }
    draw->AddRectFilled({}, display, fade(ui::ink, 0.83f));
    rect(0, 0, 960, height, ui::panel);
    rect(0, 0, 960, 3, ui::accent);
    label(22, 26, 380, 16, ui::accent, mode_display(net.match_mode()).heading);
    if (personal && survival) {
        if (const auto me = net.players().find(net.my_id()); me != net.players().end()) {
            const bool zombies = net.match_mode() == MatchMode::Zombies;
            const auto record = zombies ? me->second.best_round : me->second.best_wave;
            if (record)
                label(446, 26, 290, 16, ui::muted,
                      std::format("BEST {} {}", zombies ? "ROUND" : "WAVE", record));
        }
    }
    label(22, 60, 410, 42, ui::white, result);
    if (survival) {
        label(
            446, 60, 290, 30, ui::accent,
            std::format("{} {} REACHED", net.match_mode() == MatchMode::Zombies ? "ROUND" : "WAVE",
                        net.team_score(Team::A)));
    } else if (infected) {
        label(446, 60, 290, 21, ui::muted,
              std::format("{}   /   {} INFECTED", survivor_count(net.team_score(Team::A)),
                          net.team_score(Team::B)));
    } else if (!ffa) {
        label(446, 60, 290, 24, ui::muted,
              std::format("A   {}   /   {}   B", net.team_score(Team::A), net.team_score(Team::B)));
    }
    if (finished) {
        label(938, 26, 180, 16, ui::muted, "SERIES WINNER", true);
        label(938, 60, 180, 38, ui::accent, state.score[0] > state.score[1] ? "TEAM A" : "TEAM B",
              true);
    } else if (!series && net.party().in_lobby) {
        label(938, 26, 180, 16, ui::muted, "PARTY LOBBY", true);
        label(938, 60, 180, 32, ui::accent, "WAITING", true);
    } else {
        label(938, 26, 180, 16, ui::muted, series ? "NEXT MAP" : "NEXT MATCH", true);
        label(938, 60, 180, 38, ui::accent, std::format("00:{:02}", net.match_seconds()), true);
    }

    const auto* mvp = find_row(match_mvp(net.match_mode(), summary));
    rect(22, 96, 223, 72, mvp ? ui::accent : fade(ui::accent, 0.08f));
    if (mvp) {
        // Draw the crown directly. The scoreboard font is ASCII only.
        draw->AddTriangleFilled(at(35, 110), at(49, 120), at(37, 120), ui::ink);
        draw->AddTriangleFilled(at(45, 108), at(52, 120), at(38, 120), ui::ink);
        draw->AddTriangleFilled(at(55, 110), at(53, 120), at(41, 120), ui::ink);
        rect(37, 121, 16, 2, ui::ink);
        label(63, 116, 168, 16, ui::ink, "MATCH MVP");
        label(36, 144, 195, 25, ui::ink, mvp->name);
    } else {
        label(36, 116, 195, 16, ui::accent, "MATCH MVP");
        label(36, 144, 195, 19, ui::muted, "No qualifier");
    }
    const auto award = [&](float u, std::string_view title, std::uint8_t id, auto value) {
        rect(u, 96, 223, 72, fade(ui::accent, 0.08f));
        label(u + 14, 116, 195, 16, ui::accent, title);
        if (const auto* row = find_row(id)) {
            const auto detail = value(*row);
            const auto space = std::min(70.0f, ui::measure(21 * s, detail, true).x / s);
            label(u + 14, 144, 186 - space, 22, ui::white, row->name);
            label(u + 209, 144, space, 21, ui::accent, detail, true);
        } else {
            label(u + 14, 144, 195, 19, ui::muted, "No qualifier");
        }
    };
    award(253, "MOST DAMAGE", summary.most_damage,
          [](const MatchRow& row) { return std::to_string(row.damage); });
    award(484, "BEST ACCURACY   /   20+ SHOTS", summary.best_accuracy, accuracy);
    const auto& mode = mode_display(net.match_mode());
    if (chamber) {
        award(715, mode.award, summary.winner, [](const MatchRow& row) {
            const auto lives = lives_left(row.deaths);
            return std::format("{} {}", lives, lives == 1 ? "LIFE" : "LIVES");
        });
    } else if (infected) {
        const auto best = std::max_element(
            summary.rows.begin(), summary.rows.end(),
            [](const auto& a, const auto& b) { return a.longest_ticks < b.longest_ticks; });
        award(715, "LONGEST LIFE", best == summary.rows.end() ? kNoPlayer : best->id,
              [](const MatchRow& row) { return std::format("{}s", row.longest_ticks / 60); });
    } else {
        award(715, mode.award, summary.most_objectives,
              [](const MatchRow& row) { return std::to_string(row.objectives); });
    }

    if (personal) {
        rect(22, 176, 251, 108, fade(ui::white, 0.06f));
        label(36, 194, 223, 16, ui::accent, "YOUR MATCH");
        label(36, 225, 223, 27, ui::white,
              std::format("{} K   /   {} D   /   {} A", personal->kills, personal->deaths,
                          personal->assists));
        label(36, 258, 223, 17, ui::muted,
              std::format("{} damage   /   {} accuracy", personal->damage, accuracy(*personal)));

        rect(281, 176, 213, 108, fade(ui::white, 0.06f));
        if (const auto xp = progress.xp()) {
            const auto color = ui::name_card_color(xp->level);
            const bool up = net.level_up() && xp->level == net.summary_card(personal->id).level;
            label(295, 194, 185, 16, color,
                  std::format("{} {}", up ? "LEVEL UP TO" : "LEVEL", xp->level));
            label(295, 225, 185, 27, ui::white, std::format("+{} XP", xp->gained));
            rect(295, 247, 185, 5, ui::line);
            if (xp->fill > 0)
                rect(295, 247, 185 * xp->fill, 5, color);
            label(295, 267, 185, 15, ui::muted,
                  xp->level == kMaxProfileLevel
                      ? std::format("{} XP   /   MAX LEVEL", xp->total)
                      : std::format("{} XP to level {}", kXpPerLevel - xp->total % kXpPerLevel,
                                    xp->level + 1));
        } else {
            label(295, 194, 185, 16, ui::muted, "PROFILE");
            label(295, 226, 185, 20, ui::white, "XP unavailable");
        }

        if (progress.goal(0)) {
            for (std::size_t i = 0; i < kChallengeCount; ++i) {
                const bool weekly = i >= kDailyCount;
                const auto goal = *progress.goal(i);
                const float left = weekly ? 724.0f : 502.0f;
                const float cy = 215 + 24 * static_cast<float>(i % kDailyCount);
                if (i % kDailyCount == 0) {
                    rect(left, 176, 214, 108, fade(ui::white, 0.06f));
                    label(left + 14, 193, 186, 16, ui::accent, weekly ? "WEEKLY" : "DAILY");
                }
                const bool complete = goal.count == goal.target;
                label(left + 14, cy, 130, 16, goal.changed ? ui::white : ui::muted, goal.title);
                label(left + 200, cy, 50, 16,
                      complete       ? kTitleColor
                      : goal.changed ? ui::accent
                                     : ui::muted,
                      std::format("{} / {}", goal.count, goal.target), true);
                rect(left + 14, cy + 10, 186, 3, ui::line);
                if (goal.fill > 0)
                    rect(left + 14, cy + 10, 186 * goal.fill, 3,
                         complete       ? kTitleColor
                         : goal.changed ? ui::accent
                                        : ui::muted);
            }
        } else {
            rect(502, 176, 436, 108, fade(ui::white, 0.06f));
            label(516, 194, 408, 16, ui::muted, "CHALLENGES");
            label(516, 226, 408, 20, ui::white, "Available in public matches");
            label(516, 255, 408, 17, ui::muted, "Requires a profile and at least two players");
        }
    } else if (!net.spectator()) {
        rect(22, 176, 916, 108, fade(ui::white, 0.06f));
        label(36, 211, 888, 21, ui::white, "No personal stats for this match");
        label(36, 245, 888, 17, ui::muted,
              "Your personal results will appear after the next match");
    }
    label(36, row_top - 16, 170, 16, ui::muted, "PLAYER");
    const bool landing = net.match_mode() == MatchMode::Zombies && summary.exfil_complete;
    constexpr std::array<float, 8> columns{326, 390, 454, 536, 642, 734, 826, 924};
    const std::array<std::string_view, 8> headings{"KILLS",
                                                   "DEATHS",
                                                   "ASSISTS",
                                                   "DAMAGE",
                                                   "HITS / SHOTS",
                                                   "ACCURACY",
                                                   infected            ? "ROLE"
                                                   : mode.stat.empty() ? "OBJECTIVES"
                                                                       : mode.stat,
                                                   landing ? "ESCAPE" : "LONGEST LIFE"};
    for (std::size_t i = 0; i < columns.size(); ++i) {
        label(columns[i], row_top - 16, i < 3 ? 56.0f : 82.0f, 16, ui::muted, headings[i], true);
    }
    float top = row_top;
    for (const auto& row : summary.rows) {
        const bool mine = &row == personal;
        rect(22, top, 916, row_height - 2,
             fade(mine ? ui::accent : ui::white, mine ? 0.14f : 0.045f));
        const float cy = top + (row_height - 2) * 0.5f;
        chip(draw, at(34, cy), s, ffa ? player_color(row.id) : ui::team_tint(row.team));
        if (!ffa) {
            label(46, cy, 15, 16, ui::muted, team_name(row.team));
        }
        draw_name_card(draw, at(62, cy), 206 * s, s, net.summary_card(row.id), row.name, mine);
        const auto seconds = row.longest_ticks / 60;
        const std::array values{
            std::to_string(row.kills),
            std::to_string(row.deaths),
            std::to_string(row.assists),
            std::to_string(row.damage),
            std::format("{} / {}", row.hits, row.shots),
            accuracy(row),
            infected ? std::string(row.team == Team::A ? "SURVIVOR" : "INFECTED")
                     : std::to_string(chamber ? lives_left(row.deaths) : row.objectives),
            landing ? std::string(zombie_escaped(summary.escaped_mask, row.id) ? "ESCAPED"
                                                                               : "LEFT BEHIND")
                    : std::format("{}:{:02}", seconds / 60, seconds % 60)};
        for (std::size_t i = 0; i < columns.size(); ++i) {
            const float width = i == 4 ? 98.0f : i == 6 && infected ? 82.0f : 56.0f;
            if (landing && i == columns.size() - 1) {
                label(columns[i], cy, 88, 16,
                      zombie_escaped(summary.escaped_mask, row.id) ? ui::accent : ui::danger,
                      values[i], true);
            } else {
                label(columns[i], cy, width, 19, ui::white, values[i], true);
            }
        }
        top += row_height;
    }

    if (series) {
        label(22, vote, 515, 22, ui::accent,
              std::format("BEST OF {}   /   {}", state.picks.size(), competition_ui::score(state)));
        label(938, vote, 380, 17, ui::muted,
              finished ? (net.room_owner() ? std::format("[{}] FOR A NEW SERIES", hints.menu())
                                           : "SERIES COMPLETE")
              : summary.winner == kNoPlayer ? "DRAW   /   REPLAY THIS MAP"
                                            : "SERIES CONTINUES",
              true);
        const auto next = next_series_index(state);
        for (std::size_t i = 0; i < state.picks.size(); ++i) {
            const float u = 22 + static_cast<float>(i) * 184;
            const bool upcoming = !finished && i == next;
            rect(u, vote + 20, 178, 70,
                 fade(upcoming ? ui::accent : ui::white, upcoming ? 0.18f : 0.08f));
            const auto tag = upcoming           ? "NEXT"
                             : i <= state.index ? "PLAYED"
                             : finished         ? "UNUSED"
                                                : "MAP";
            label(u + 12, vote + 41, 154, 16, upcoming ? ui::accent : ui::muted,
                  std::format("{}   /   {}", i + 1, tag));
            label(u + 12, vote + 68, 154, 24, ui::white,
                  competition_ui::arena(state.maps[state.picks[i]]));
        }
        return;
    }
    if (net.spectator())
        return;
    const auto& choices = net.vote_choices();
    label(22, vote, 380, 19, ui::accent, "VOTE FOR THE NEXT MATCH");
    if (net.library().can_vote(net.server_map()))
        label(938, vote, 490, 16, ui::accent,
              "U to upvote this map if published   /   Menu > Map Library", true);
    else
        label(938, vote, 490, 16, ui::muted, "Use the keys shown to vote or change your pick",
              true);
    for (std::size_t i = 0; i < choices.size(); ++i) {
        const auto& choice = choices[i];
        const float u = 22 + static_cast<float>(i) * 308;
        rect(u, vote + 20, 300, 70, fade(ui::white, 0.09f));
        const auto key = hints.vote(i);
        const float key_size = key.size() == 1 ? 24.0f : 16.0f;
        const float key_width =
            std::clamp(ui::measure(key_size * s, key, true).x / s + 12, 34.0f, 80.0f);
        rect(u + 12, vote + 38, key_width, 34, ui::accent);
        const float fit = std::min(
            1.0f, (key_width - 6) * s / std::max(1.0f, ui::measure(key_size * s, key, true).x));
        ui::text(draw, at(u + 12 + key_width * 0.5f, vote + 55), key_size * fit * s, ui::ink, key,
                 {0.5f, 0.5f}, true);
        const float start = 26 + key_width;
        if (choice.map.starts_with(kCustomMapPrefix))
            label(u + start, vote + 43, 225 - start, 23, ui::accent,
                  "FEATURED " + choice.map.substr(kCustomMapPrefix.size(), 6));
        else
            label(u + start, vote + 43, 225 - start, 23, ui::white,
                  competition_ui::arena(choice.map));
        label(u + start, vote + 68, 225 - start, 16, ui::muted, mode_display(choice.mode).heading);
        label(u + 286, vote + 43, 52, 24, ui::accent, std::to_string(choice.votes), true);
        label(u + 286, vote + 68, 52, 15, ui::muted, choice.votes == 1 ? "VOTE" : "VOTES", true);
    }
}

void draw_scores(ImDrawList* draw, const NetClient& net, bool rated, bool touch_scores) {
    const auto display = ImGui::GetIO().DisplaySize;
    const bool ended = net.match_phase() == MatchPhase::Ended;
    const auto& board = net.leaderboard();
    const bool careers = !board.entries.empty() || !board.rated.empty() || !board.escapes.empty();
    const bool ranks =
        std::any_of(net.players().begin(), net.players().end(),
                    [](const auto& entry) { return entry.second.tier != RankTier::Unranked; });
    const bool titles = std::any_of(net.players().begin(), net.players().end(),
                                    [](const auto& entry) { return entry.second.badge != 0; });
    const bool emblems =
        std::any_of(net.players().begin(), net.players().end(),
                    [](const auto& entry) { return entry.second.equipped.emblem != 0; });
    const float roster_width = (mode_display(net.match_mode()).stat.empty() ? 470.0f : 534.0f) +
                               (net.match_mode() == MatchMode::Zombies ? 95.0f : 0.0f) +
                               (ranks ? 58.0f : 0.0f) + (titles ? 58.0f : 0.0f) +
                               (emblems ? 23.0f : 0.0f);
    const bool survival = coop_mode(net.match_mode());
    const float career_width = survival || rated ? 487.0f : 420.0f;
    const float both_width = roster_width + 60 + career_width;
    const bool stacked = careers && display.x < both_width * ui::scale() && display.x < display.y;
    std::vector<Row> rows(net.scores().begin(), net.scores().end());
    const auto score = [&](const Row& row) {
        return live_objective_score(net.match_mode(), net.objectives(), row.first,
                                    row.second.deaths);
    };
    std::stable_sort(rows.begin(), rows.end(), [&](const Row& a, const Row& b) {
        if (score(a) != score(b))
            return score(a) > score(b);
        return a.second.kills > b.second.kills;
    });

    // Keep both teams and the footer inside a 720-unit viewport at full
    // scale. In portrait windows put the career records below the roster.
    const float row_height = score_row_height(rows.size(), 448);
    const float roster =
        (free_for_all(net.match_mode()) ? 38 : 88) + static_cast<float>(rows.size()) * row_height;
    const auto record_count =
        rated ? board.rated.size() : std::max(board.entries.size(), board.escapes.size());
    const float records = careers ? 76 + std::max(1.0f, static_cast<float>(record_count)) * 29 : 0;
    const float h =
        (ended ? 120.0f : 146.0f) + (stacked ? roster + 14 + records : std::max(roster, records));
    const float w = !careers  ? std::max(612.0f, roster_width + 40)
                    : stacked ? roster_width + 40
                              : both_width;
    const float s = std::min({ui::scale(), display.x / (w + 32), display.y / (h + 32)});
    if (s <= 0.0f) {
        return;
    }
    const float x = (display.x - w * s) * 0.5f;
    const float y = (display.y - h * s) * 0.5f;
    const float right = x + w * s;
    draw->AddRectFilled({}, display, fade(ui::ink, 0.60f));
    draw->AddRectFilled({x, y}, {right, y + h * s}, ui::panel);
    draw->AddRect({x, y}, {right, y + h * s}, ui::line);
    draw->AddRectFilled({x, y}, {right, y + 3 * s}, ui::accent);
    ui::text(draw, {x + 22 * s, y + 26 * s}, 16 * s, ui::accent,
             mode_display(net.match_mode()).heading, {0, 0.5f}, true);
    draw_progress(draw, {x + (w / 2 + 30) * s, y + 26 * s}, s, net);
    cell(draw, {x + 22 * s, y + 61 * s}, (w - 194) * s, 40 * s, ui::white, result_title(net, rows),
         false, true);
    const bool ladder =
        net.match_phase() == MatchPhase::Playing && net.match_mode() == MatchMode::GunGame;
    const bool round_clock =
        net.match_phase() == MatchPhase::Playing && net.match_mode() == MatchMode::Search;
    const bool wave = net.match_phase() == MatchPhase::Playing && survival;
    const bool chamber =
        net.match_phase() == MatchPhase::Playing && net.match_mode() == MatchMode::Oitc;
    const int seconds = round_clock ? (net.round().ticks + 59) / 60 : net.match_seconds();
    ui::text(draw, {right - 22 * s, y + 26 * s}, 15 * s, ui::muted,
             net.match_phase() == MatchPhase::Warmup ? "WARMUP"
             : ended                                 ? "NEXT MATCH"
             : ladder                                ? (net.spectator() ? "TOP RUNG" : "YOUR RUNG")
             : wave        ? (net.match_mode() == MatchMode::Zombies ? "ROUND" : "WAVE")
             : chamber     ? "PLAYERS LEFT"
             : round_clock ? "ROUND TIME"
                           : "TIME LEFT",
             {1, 0.5f}, true);
    ui::text(draw, {right - 22 * s, y + 61 * s}, 36 * s, ended ? ui::accent : ui::white,
             chamber  ? std::to_string(net.chamber_contenders())
             : wave   ? std::to_string(net.team_score(Team::A))
             : ladder ? std::format("{} / {}",
                                    net.spectator() && !rows.empty()
                                        ? score(rows.front())
                                        : live_objective_score(net.match_mode(), net.objectives(),
                                                               net.my_id()),
                                    kGunLadder.size())
                      : std::format("{:02}:{:02}", seconds / 60, seconds % 60),
             {1, 0.5f}, true);
    const ImVec2 origin{x + 20 * s, y + 98 * s};
    draw_roster(draw, origin, (careers ? roster_width : w - 40) * s, s, net, rows, row_height * s);
    if (careers) {
        const ImVec2 pos = stacked ? ImVec2{origin.x, origin.y + (roster + 14) * s}
                                   : ImVec2{origin.x + (roster_width + 20) * s, origin.y};
        draw_careers(draw, pos, (stacked ? w - 40 : career_width) * s, s, net, rated, touch_scores);
    }
    if (!ended) {
        const float footer = y + (h - 22) * s;
        if (net.spectator()) {
            cell(draw, {origin.x, footer}, (w - 160) * s, 16 * s, ui::muted,
                 "Follow a player with 1-8 or Shift+1-8.");
        } else if (net.match_phase() == MatchPhase::Playing && net.room_settings().pauses) {
            const auto& pauses = net.competition().pauses;
            cell(draw, {origin.x, footer}, (w - 160) * s, 16 * s, ui::muted,
                 std::format("{}   /   Pauses  A {}   /   B {}",
                             touch_scores ? "Report via Menu / Players" : "R to report   /   Esc",
                             pauses[0], pauses[1]));
        } else if (std::any_of(net.players().begin(), net.players().end(), [&](const auto& entry) {
                       return entry.first != net.my_id() && !entry.second.bot;
                   })) {
            cell(draw, {origin.x, footer}, (w - 160) * s, 16 * s, ui::muted,
                 touch_scores ? "Report via Menu / Players."
                              : "R to report   /   Mute with 1-8 or Shift+1-8.");
        }
        ui::text(draw, {right - 20 * s, footer}, 16 * s, ui::muted,
                 std::format("{} / {} PLAYERS", rows.size(), kMaxPlayers), {1, 0.5f}, true);
    }
}

void draw_feed(ImDrawList* draw, const NetClient& net, const std::deque<KillFeedEntry>& feed,
               const ChallengeNotice* notice, const HudBindings& hints) {
    const auto display = ImGui::GetIO().DisplaySize;
    const auto hud = hud_layout({display.x, display.y}, ui::scale(), hints.settings, hints.touch);
    const float right = hud.feed.right();
    const float s = std::min(hud.score_scale, hud.feed.w / 238);
    if (s <= 0 || hud.feed.h <= 0)
        return;
    const float max_width = std::min(398 * s, hud.feed.w);
    float y = hud.feed.y;
    if (notice)
        y += draw_challenge_notice(draw, {right, y},
                                   std::min({s, hud.feed.w / 254, hud.feed.h / 54}), *notice);
    for (const auto& entry : feed) {
        if (hints.settings.hud.minimal || y + 30 * s > hud.feed.bottom())
            break;
        const float alpha = std::clamp(entry.ttl, 0.0f, 1.0f);
        const float cy = y + 15 * s;
        const float size = 16 * s;
        if (!entry.announcement.empty()) {
            const float w = std::min(max_width, ui::measure(size, entry.announcement).x + 38 * s);
            const float left = right - w;
            draw->AddRectFilled({left, y}, {right, y + 30 * s}, fade(ui::panel, alpha));
            draw->AddQuadFilled({left + 14 * s, cy - 6 * s}, {left + 20 * s, cy},
                                {left + 14 * s, cy + 6 * s}, {left + 8 * s, cy},
                                fade(ui::accent, alpha));
            cell(draw, {left + 28 * s, cy}, w - 38 * s, size, fade(ui::white, alpha),
                 entry.announcement);
        } else {
            const auto tag = entry.headshot ? "HEADSHOT" : "killed";
            const float gap = ui::measure(14 * s, tag, true).x + 20 * s;
            const float first_icon = entry.killer_emblem ? 20 * s : 0.0f;
            const float second_icon = entry.victim_emblem ? 20 * s : 0.0f;
            const float fixed = gap + 48 * s + first_icon + second_icon;
            const float space = (max_width - fixed) * 0.5f;
            const float killer = std::min(space, ui::measure(size, entry.killer_name).x);
            const float victim = std::min(space, ui::measure(size, entry.victim_name).x);
            const float left = right - killer - victim - fixed;
            const float second = left + 24 * s + first_icon + killer + gap;
            draw->AddRectFilled({left, y}, {right, y + 30 * s}, fade(ui::panel, alpha));
            const auto name = [&](float x, std::uint8_t id, const std::string& text, float width,
                                  std::uint8_t emblem) {
                chip(draw, {x + 4 * s, cy}, s, match_player_color(net, id), alpha);
                const auto color = fade(id == net.my_id() ? ui::accent : ui::white, alpha);
                if (emblem) {
                    ui::draw_cosmetic_art(draw, {x + 22 * s, cy}, 16 * s, CosmeticKind::Emblem,
                                          emblem, color);
                    x += 20 * s;
                }
                cell(draw, {x + 14 * s, cy}, width, size, color, text);
            };
            name(left + 10 * s, entry.killer, entry.killer_name, killer, entry.killer_emblem);
            if (!draw_kill_source(entry.source, alpha, draw, {second - gap * 0.5f, cy}, 18 * s)) {
                ui::text(draw, {second - gap * 0.5f, cy}, 14 * s,
                         fade(entry.headshot ? ui::accent : ui::muted, alpha), tag, {0.5f, 0.5f},
                         true);
            }
            name(second, entry.victim, entry.victim_name, victim, entry.victim_emblem);
        }
        y += 34 * s;
    }
}

std::string_view killing_weapon(const DeathRecapMsg& death) {
    switch (death.source) {
        case KillSource::Weapon:
            return death.killer == kNoPlayer ? "Environment" : kWeaponLabels[death.weapon];
        case KillSource::Grenade:
            return "Frag";
        case KillSource::Rocket:
            return "Rocket";
        case KillSource::Airstrike:
            return "Airstrike";
        case KillSource::Sentry:
            return "Sentry";
        case KillSource::Zombie:
            return "Horde";
    }
    return {};
}

void draw_death(ImDrawList* draw, const NetClient& net) {
    const auto display = ImGui::GetIO().DisplaySize;
    const float s = std::min({ui::scale(), display.x / 390, display.y / 540});
    const float x = display.x * 0.5f;
    const auto& recap = net.death_recap();
    const float y = display.y * (recap ? 0.61f : 0.68f);
    const bool replay = !net.kill_cam().empty() && !net.uses_team_camera();
    const float left = x - 180 * s;
    const float right = x + 180 * s;
    draw->AddRectFilled({left, y}, {right, y + (recap ? 145 : replay ? 93 : 58) * s}, ui::panel);
    draw->AddRectFilled({left, y}, {right, y + 3 * s}, ui::danger);
    const auto title =
        net.match_mode() == MatchMode::Oitc && net.match_phase() == MatchPhase::Playing
            ? (net.chamber_lives(net.my_id()) ? "RESPAWNING" : "OUT OF LIVES")
        : net.infected() ? "YOU ARE INFECTED"
                         : "ELIMINATED";
    ui::text(draw, {x, y + 30 * s}, 32 * s, ui::white, title, {0.5f, 0.5f}, true);
    if (recap) {
        const bool self = recap->killer == net.my_id();
        const bool world = recap->killer == kNoPlayer;
        const std::string_view name = self                                  ? "Self"
                                      : recap->source == KillSource::Zombie ? "Zombie"
                                      : world ? "World"
                                              : std::string_view(net.recap_name());
        const float row = y + 63 * s;
        cell(draw, {left + 13 * s, row}, 200 * s, 19 * s, ui::white,
             std::format("{}{}", replay ? "KILL CAM  /  " : "", name), false, true);
        cell(draw, {right - 13 * s, row}, 122 * s, 19 * s, ui::accent, killing_weapon(*recap), true,
             true);
        draw->AddLine({left + 13 * s, y + 82 * s}, {right - 13 * s, y + 82 * s}, ui::line);
        const auto column = [&](float offset, std::string_view label, std::string_view value) {
            ui::text(draw, {x + offset * s, y + 99 * s}, 14 * s, ui::muted, label, {0.5f, 0.5f},
                     true);
            ui::text(draw, {x + offset * s, y + 123 * s}, 22 * s, ui::white, value, {0.5f, 0.5f},
                     true);
        };
        column(-117, "DEALT", std::format("{:.0f}", recap->dealt));
        column(0, "RECEIVED", std::format("{:.0f}", recap->received));
        column(117, "KILLER HP", world || self ? "-" : std::format("{:.0f}", recap->health));
    } else if (replay) {
        const auto id = net.kill_cam_killer();
        const auto name = net.player_name(id);
        const float width = std::min(212 * s, ui::measure(18 * s, name).x);
        const float start = x - (width + 102 * s) * 0.5f;
        const float mid = y + 68 * s;
        ui::text(draw, {start, mid}, 16 * s, ui::muted, "KILL CAM", {0, 0.5f}, true);
        chip(draw, {start + 88 * s, mid}, s, match_player_color(net, id));
        cell(draw, {start + 102 * s, mid}, width, 18 * s, ui::white, name);
    }
}

void draw_pause(ImDrawList* draw, const NetClient& net, const HudBindings& hints) {
    const auto display = ImGui::GetIO().DisplaySize;
    const float s = std::min({ui::scale(), display.x / 430, display.y / 720});
    const bool active = net.paused();
    // The pending Search notice sits below the objective strip. The actual
    // pause must leave the round result in the middle readable.
    const float x = display.x * 0.5f;
    const float y = active ? display.y * 0.31f : 117 * s;
    const float h = active ? 72.0f : 28.0f;
    draw->AddRectFilled({x - 184 * s, y}, {x + 184 * s, y + h * s}, ui::panel);
    ui::text(draw, {x, y + (active ? 23 : 14) * s}, (active ? 26 : 17) * s, ui::accent,
             competition_ui::pause_status(net.competition()), {0.5f, 0.5f}, true);
    if (active) {
        ui::text(draw, {x, y + 50 * s}, 17 * s, ui::white,
                 net.room_owner() ? std::format("[{}] TO RESUME EARLY", hints.menu())
                                  : "Waiting for play to resume",
                 {0.5f, 0.5f}, true);
        const float fraction = static_cast<float>(net.competition().pause_ticks) / kPauseTicks;
        draw->AddRectFilled({x - 184 * s, y + (h - 3) * s},
                            {x + (368 * fraction - 184) * s, y + h * s}, ui::accent);
    }
}

}  // namespace

void draw_match_panels(NetClient& net, const std::deque<KillFeedEntry>& feed, bool scores_open,
                       bool rating_order, bool touch_scores, const HudBindings& hints) {
    const auto display = ImGui::GetIO().DisplaySize;
    if (display.x <= 0 || display.y <= 0) {
        return;
    }
    auto* draw = ImGui::GetBackgroundDrawList();
    const auto notice = net.challenges().show(ImGui::GetIO().DeltaTime);
    if (scores_open && net.match_phase() == MatchPhase::Ended && net.summary()) {
        net.results().advance(ImGui::GetIO().DeltaTime);
        draw_summary(draw, net, *net.summary(), hints);
    } else if (scores_open) {
        draw_scores(draw, net, rating_order, touch_scores);
    } else {
        if (net.spectator() || !net.rules().hardcore)
            draw_feed(draw, net, feed, notice ? &*notice : nullptr, hints);
        if (!net.spectator() && !net.self_alive() &&
            (!net.uses_team_camera() || net.death_recap())) {
            draw_death(draw, net);
        }
        if (net.competition().pause_team != kNoPlayer)
            draw_pause(draw, net, hints);
    }
    if (scores_open && notice)
        draw_challenge_banner(draw, *notice);
}

void draw_match_chat(NetClient& net, const std::deque<ChatEntry>& log, double time, bool& open,
                     bool& focus_pending, std::span<char> input, bool scores_open,
                     const HudBindings& hints) {
    if (!open && (scores_open || log.empty())) {
        return;
    }
    auto* draw = ImGui::GetBackgroundDrawList();
    const auto display = ImGui::GetIO().DisplaySize;
    const float s = ui::scale();
    const float x = 22 * s;
    const float w = std::min(482 * s, display.x - 2 * x);
    if (w < 100 * s) {
        return;
    }
    const auto hud = hud_layout({display.x, display.y}, s, hints.settings, hints.touch);
    float y = scores_open || !net.self_alive()
                  ? display.y - 20 * s
                  : std::min(hud.armor.y, hud.hotbar.w > 0 ? hud.hotbar.y : display.y) - 4 * s;
    if (open) {
        y -= 72 * s;
        ImGui::SetNextWindowPos({x, y});
        ImGui::SetNextWindowSize({w, 72 * s});
        ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, {10 * s, 8 * s});
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, {8 * s, 7 * s});
        ImGui::PushStyleColor(ImGuiCol_WindowBg, ui::ink);
        ImGui::Begin("##match_chat", nullptr,
                     ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings |
                         ImGuiWindowFlags_NoMove);
        ImGui::SetWindowFontScale(s);
        if (focus_pending) {
            ImGui::SetKeyboardFocusHere();
            focus_pending = false;
        }
        ImGui::SetNextItemWidth(-1.0f);
        const char* hint = net.spectator() ? "Message spectators" : "Message everyone";
        if (ImGui::InputTextWithHint("##message", hint, input.data(),
                                     std::min(input.size(), kMaxChatLength + 1),
                                     ImGuiInputTextFlags_EnterReturnsTrue)) {
            net.send_chat(input.data());
            input.front() = '\0';
            open = false;
        }
        auto* panel = ImGui::GetWindowDrawList();
        ui::text(panel, {x + 12 * s, y + 54 * s}, 15 * s, ui::accent,
                 net.spectator() ? "SPECTATORS" : "ALL", {0, 0.5f}, true);
        const float room = w - (net.spectator() ? 110.0f : 70.0f) * s;
        if (room > 0)
            cell(panel, {x + w - 12 * s, y + 54 * s}, room, 14 * s, ui::muted,
                 "Enter to send    Esc to cancel", true);
        ImGui::End();
        ImGui::PopStyleColor();
        ImGui::PopStyleVar(2);
        y -= 6 * s;
    }
    // Fit the newest messages first. Use the same font and wrap width for
    // measurement and drawing, including long messages with no spaces.
    constexpr double kVisibleSeconds = 8.0;
    constexpr double kFadeSeconds = 1.5;
    const float size = 17 * s;
    const float wrap = w - 22 * s;
    auto* font = ImGui::GetFont();
    for (auto it = log.rbegin(); it != log.rend(); ++it) {
        const double age = time - it->received;
        const float alpha = open ? 1.0f
                                 : static_cast<float>(std::clamp(
                                       1.0 - (age - kVisibleSeconds) / kFadeSeconds, 0.0, 1.0));
        if (alpha <= 0) {
            break;
        }
        // Spectator messages arrive with the sender already in the text.
        const std::string line = it->name.empty() ? it->text : it->name + ": " + it->text;
        const ImVec2 extent = font->CalcTextSizeA(size, FLT_MAX, wrap, line.c_str());
        const float h = extent.y + 10 * s;
        y -= h;
        if (y < (open ? 12 * s : display.y * 0.38f)) {
            break;
        }
        draw->AddRectFilled({x, y}, {x + std::min(extent.x + 22 * s, w), y + h},
                            fade(ui::panel, alpha));
        // A player can type "Server" as a name, but only the reserved
        // sender gets the coloured stripe and text.
        constexpr ImU32 server = IM_COL32(120, 224, 255, 255);
        if (it->server)
            draw->AddRectFilled({x, y}, {x + 3 * s, y + h}, fade(server, alpha));
        const auto colour = it->server ? server : it->mine ? ui::accent : ui::white;
        draw->AddText(font, size, {x + 11 * s, y + 5 * s}, fade(colour, alpha), line.c_str(),
                      nullptr, wrap);
        y -= 3 * s;
    }
}

}  // namespace game
