#include "game/client/mode_display.h"

#include <cstdint>
#include <string>

#include <catch2/catch_test_macros.hpp>

#include "engine/platform/input.h"
#include "game/client/scoreboard.h"

namespace {

using namespace game;

TEST_CASE("the scoreboard gives each slot its own shortcut", "[client][scoreboard]") {
    CHECK(PlayerShortcut{0}.label() == "[1]");
    CHECK(PlayerShortcut{7}.label() == "[8]");
    CHECK(PlayerShortcut{8}.label() == "[Shift+1]");
    CHECK(PlayerShortcut{15}.label() == "[Shift+8]");
    for (std::uint8_t slot = 0; slot < kMaxPlayers; ++slot) {
        eng::InputState input;
        if (slot >= 8)
            input.apply_key(slot % 2 ? eng::Key::LeftShift : eng::Key::RightShift, true);
        input.apply_key(static_cast<eng::Key>(static_cast<int>(eng::Key::Num1) + slot % 8), true);
        for (std::uint8_t id = 0; id < kMaxPlayers; ++id)
            CHECK(PlayerShortcut{id}.pressed(input) == (slot == id));
        input.begin_frame();
        CHECK_FALSE(PlayerShortcut{slot}.pressed(input));
    }
    eng::InputState movement;
    movement.apply_key(eng::Key::Space, true);
    movement.apply_key(eng::Key::LeftShift, true);
    for (std::uint8_t id = 0; id < kMaxPlayers; ++id)
        CHECK_FALSE(PlayerShortcut{id}.pressed(movement));
}

TEST_CASE("a full scoreboard preserves space for the level badges", "[client][scoreboard]") {
    CHECK(score_row_height(8, 272) == 34.0f);
    CHECK(score_row_height(kMaxPlayers, 272) >= 24.0f);
    CHECK(score_row_height(kMaxPlayers, 448) * kMaxPlayers <= 448.0f);
}

TEST_CASE("the Gun Game scoreboard and feed use one-based ladder positions", "[client][modes]") {
    ObjectiveState state;
    state.mode = MatchMode::GunGame;
    state.rungs[2] = 7;
    CHECK(mode_display(state.mode).stat == "RUNG");
    CHECK(live_objective_score(state.mode, state, 1) == 1);
    CHECK(live_objective_score(state.mode, state, 2) == 8);
    const auto up = objective_event_text({ObjectiveKind::Promoted, 7, 2}, "Ada");
    CHECK(up.contains("knife"));
    CHECK(up.contains("rung 8"));
    const auto down = objective_event_text({ObjectiveKind::Demoted, 0, 2}, "Ada");
    CHECK(down.contains("pistol"));
    CHECK(down.contains("rung 1"));
}

TEST_CASE("team mode scoreboards discard stale objectives across a map change", "[client][modes]") {
    ObjectiveState state;
    state.mode = MatchMode::KillConfirmed;
    state.objective_counts[5] = 3;
    CHECK(mode_display(state.mode).stat == "TAGS");
    CHECK(live_objective_score(state.mode, state, 5) == 3);
    CHECK(live_objective_score(MatchMode::Hardpoint, state, 5) == 0);
    CHECK(live_objective_score(MatchMode::GunGame, state, 5) == 0);
    state.mode = MatchMode::Hardpoint;
    state.objective_counts[5] = 120;
    CHECK(live_objective_score(state.mode, state, 5) == 120);
    CHECK(live_objective_score(state.mode, state, kNoPlayer) == 0);
}

TEST_CASE("Co-op scoreboards count each player's revives", "[client][survival][zombies]") {
    ObjectiveState state;
    state.mode = MatchMode::Survival;
    state.objective_counts[15] = 4;
    CHECK(mode_display(state.mode).menu == "Survival");
    CHECK(mode_display(state.mode).stat == "REVIVES");
    CHECK(mode_display(state.mode).award == "MOST REVIVES");
    CHECK(live_objective_score(state.mode, state, 15) == 4);
    CHECK(live_objective_score(state.mode, state, 0) == 0);
    CHECK(live_objective_score(MatchMode::Hardpoint, state, 15) == 0);
    state.mode = MatchMode::Zombies;
    state.objective_counts[5] = 2;
    CHECK(mode_display(state.mode).menu == "Zombies");
    CHECK(mode_display(state.mode).stat == "REVIVES");
    CHECK(mode_display(state.mode).award == "MOST REVIVES");
    CHECK(live_objective_score(state.mode, state, 5) == 2);
    CHECK(live_objective_score(MatchMode::Survival, state, 5) == 0);
}

TEST_CASE("the party HUD names each side and ranks Chamber players by lives", "[client][modes]") {
    CHECK(mode_display(MatchMode::Infected).menu == "Infected");
    CHECK(infected_side(Team::A) == "SURVIVORS");
    CHECK(infected_side(Team::B) == "INFECTED");
    CHECK(survivor_count(1) == "1 SURVIVOR");
    CHECK(survivor_count(2) == "2 SURVIVORS");
    ObjectiveState state;
    state.mode = MatchMode::Oitc;
    state.objective_counts[1] = 99;
    CHECK(mode_display(state.mode).menu == "One in the Chamber");
    CHECK(mode_display(state.mode).stat == "LIVES");
    CHECK(live_objective_score(state.mode, state, 1, 0) == 3);
    CHECK(live_objective_score(state.mode, state, 1, 2) == 1);
    CHECK(live_objective_score(state.mode, state, 1, 3) == 0);
    CHECK(live_objective_score(state.mode, state, 1, 4) == 0);
    CHECK(live_objective_score(state.mode, state, kNoPlayer, 1) == 0);
    state.mode = MatchMode::Infected;
    CHECK(live_objective_score(MatchMode::Oitc, state, 1, 1) == 0);
}

TEST_CASE("the feed distinguishes tag actions and announces the next hill", "[client][modes]") {
    CHECK(objective_event_text({ObjectiveKind::Confirmed, 0, 1, Team::B}, "Bo") ==
          "Bo confirmed a kill for team B");
    CHECK(objective_event_text({ObjectiveKind::Denied, 0, 2, Team::A}, "Ada") ==
          "Ada denied a kill");
    CHECK(objective_event_text({ObjectiveKind::HillChanged, 0}, "") == "Hardpoint moved to hill 1");
}

}  // namespace
