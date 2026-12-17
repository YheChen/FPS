#include "game/shared/bot_tactics.h"

#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cstdint>

namespace {

TEST_CASE("retreat bypasses armor, ammo and unavailable medical supplies", "[bot][tactics]") {
    using enum game::PickupKind;
    const std::array<game::PickupSpawn, 5> items{{{Armor, {0, 0, 1}, 20},
                                                  {Ammo, {0, 0, 2}, 20},
                                                  {SmallHealth, {0, 0, 3}, 20},
                                                  {LargeHealth, {0, 0, 8}, 20},
                                                  {SmallHealth, {0, 0, 5}, 20}}};
    std::array<std::uint16_t, 5> timers{0, 0, 10, 0, 0};
    const glm::vec3 friend_position{1, 0, 0};
    CHECK(game::retreat_goal({}, items, timers, friend_position) == items[4].position);
    timers[3] = timers[4] = 15;
    CHECK(game::retreat_goal({}, items, timers, friend_position) == friend_position);
    CHECK_FALSE(game::retreat_goal({}, items, timers, std::nullopt));
    CHECK(game::needs_cover(100, true, 1));
    CHECK(game::needs_cover(100, false, 2));
    CHECK(game::needs_cover(45, false, 1));
    CHECK_FALSE(game::needs_cover(100, false, 1));
    CHECK_FALSE(game::needs_cover(20, true, 0));
}

TEST_CASE("double flag steals leave one escort and the closest two pursuers", "[bot][tactics]") {
    using enum game::FlagDuty;
    game::ObjectiveState flags;
    flags.mode = game::MatchMode::Ctf;
    flags.flags[0] = {game::FlagStatus::Carried, 6, {0, 0, 0}};
    flags.flags[1] = {game::FlagStatus::Carried, 1, {7, 0, 0}};
    game::Contestants team{};
    for (std::uint8_t id = 0; id < 6; ++id)
        team[id] = {game::Team::A, {static_cast<float>(id), 0, 0}, true};
    team[1].position = flags.flags[1].position;
    team[6] = {game::Team::B, {}, true};
    const auto order = game::flag_duties(flags, team, game::Team::A);
    CHECK(order[1] == Carry);
    CHECK(order[5] == Escort);
    CHECK(order[0] == Recover);
    CHECK(order[2] == Recover);
    CHECK(order[3] == Attack);
    CHECK(order[4] == Attack);
    team[5].alive = false;
    CHECK(game::flag_duties(flags, team, game::Team::A)[4] == Escort);
}
}  // namespace
