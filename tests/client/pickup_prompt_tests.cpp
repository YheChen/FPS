#include <array>
#include <cstdint>

#include <catch2/catch_test_macros.hpp>

#include "game/client/pickup_prompt.h"
#include "game/shared/interaction.h"

TEST_CASE("Pickup highlight uses real collection rules and rejects hidden or cooling pads",
          "[hud][pickup]") {
    using namespace game;
    std::array items{PickupSpawn{PickupKind::Armor, {0, 0, -2}, 120},
                     PickupSpawn{PickupKind::SmallHealth, {0, 0, -2}, 120},
                     PickupSpawn{PickupKind::Ammo, {0, 0, 2}, 120}};
    std::array<std::uint16_t, 3> cooldowns{};
    Health hp{75, 100, kMaxArmor};
    const Loadout loadout;
    const Arsenal arsenal;
    const auto select = [&](bool visible) {
        return pickup_prompt(items, cooldowns, hp, loadout, arsenal, {0, 0.62f, 0}, {0, 0, -1},
                             [visible](auto) { return visible; });
    };
    const auto result = select(true);
    REQUIRE(result);
    CHECK(result->index == 1u);
    CHECK(result->useful);
    CHECK(hp.current == 75.0f);
    CHECK_FALSE(select(false));
    cooldowns[1] = 5;
    REQUIRE(select(true));
    CHECK_FALSE(select(true)->useful);
    hp.armor = 0;
    CHECK(select(true)->useful);
    cooldowns[0] = 1;
    CHECK_FALSE(select(true));
}

TEST_CASE("Stationary interaction stops on a blocked stride, jump or slide", "[hud][holds]") {
    using namespace game;
    PlayerState state;
    state.on_ground = true;
    InputCommand cmd;
    cmd.buttons = static_cast<std::uint16_t>(Button::Use);
    CHECK_FALSE(moving_for_interaction(state, cmd));
    for (auto button : {Button::Forward, Button::Back, Button::Left, Button::Right, Button::Jump}) {
        auto moved = cmd;
        moved.buttons |= static_cast<std::uint16_t>(button);
        CHECK(moving_for_interaction(state, moved));
    }
    state.on_ground = false;
    CHECK(moving_for_interaction(state, cmd));
    state.on_ground = true;
    state.velocity.z = 0.2f;
    CHECK(moving_for_interaction(state, cmd));
}
