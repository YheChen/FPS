#include "game/client/mode_display.h"

#include <string>

#include <catch2/catch_test_macros.hpp>

namespace {

using namespace game;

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

TEST_CASE("the feed distinguishes tag actions and announces the next hill", "[client][modes]") {
    CHECK(objective_event_text({ObjectiveKind::Confirmed, 0, 1, Team::B}, "Bo") ==
          "Bo confirmed a kill for team B");
    CHECK(objective_event_text({ObjectiveKind::Denied, 0, 2, Team::A}, "Ada") ==
          "Ada denied a kill");
    CHECK(objective_event_text({ObjectiveKind::HillChanged, 0}, "") == "Hardpoint moved to hill 1");
}

}  // namespace
