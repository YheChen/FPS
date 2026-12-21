#include "game/shared/survival.h"

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

#include <glm/glm.hpp>

#include "engine/physics/character_controller.h"
#include "game/shared/player_movement.h"
#include "game/shared/rng.h"
#include "game/shared/weapon.h"

namespace game {

SurvivalEnemy survival_enemy(std::uint16_t wave, std::uint16_t index) {
    const auto skill = wave <= 3   ? BotSkill::Easy
                       : wave <= 6 ? BotSkill::Normal
                       : wave <= 9 ? BotSkill::Hard
                                   : BotSkill::Deadly;
    // Send the boss first so even a full room gets the fight on wave five.
    if (wave != 0 && wave % 5 == 0 && index == 0)
        return {skill, kRocketSlot, true};

    constexpr std::array easy{kPistolSlot, kSmgSlot};
    constexpr std::array normal{kSmgSlot, kShotgunSlot, kRifleSlot};
    constexpr std::array hard{kSmgSlot, kShotgunSlot, kRifleSlot, kLmgSlot, kSniperSlot};
    const auto roll = hash_combine(wave, index);
    if (skill == BotSkill::Easy)
        return {skill, easy[roll % easy.size()], false};
    if (skill == BotSkill::Normal)
        return {skill, normal[roll % normal.size()], false};
    return {skill, hard[roll % hard.size()], false};
}

bool safe_survival_spawn(const eng::PhysicsWorld& world, glm::vec3 position,
                         std::span<const glm::vec3> humans, const MoveConfig& movement) {
    // Test the whole team's distance before spending any rays.
    for (const auto& human : humans) {
        if (glm::distance(human, position) < 15.0f)
            return false;
    }
    for (const auto& human : humans) {
        // A crate can hide the chest while leaving the head visible. Check
        // both stances so ducking or standing never reveals a spawning bot.
        const auto delta = position - human;
        const auto side = glm::vec3{delta.z, 0, -delta.x};
        constexpr float radius = eng::CharacterConfig{}.radius;
        const auto shoulder = side * (radius / std::max(0.001f, glm::length(side)));
        const auto chest = position + glm::vec3{0, 0.7f * movement.stand_height, 0};
        const auto head = position + glm::vec3{0, 0.93f * movement.stand_height, 0};
        const auto waist = position + glm::vec3{0, 0.48f * movement.stand_height, 0};
        const auto feet = position + glm::vec3{0, 0.05f * movement.stand_height, 0};
        const std::array targets{head, chest, waist, feet, chest + shoulder, chest - shoulder};
        for (const auto height : std::array{movement.eye_height, movement.crouch_eye_height}) {
            const auto eye = human + glm::vec3{0, height, 0};
            for (const auto& target : targets) {
                const auto ray = target - eye;
                const float distance = glm::length(ray);
                if (!world.raycast(eye, ray / distance, distance))
                    return false;
            }
        }
    }
    return !humans.empty();
}

std::optional<glm::vec3> survival_spawn(const eng::PhysicsWorld& world, const NavGrid& nav,
                                        std::span<const glm::vec3> markers,
                                        std::span<const glm::vec3> humans,
                                        std::span<const glm::vec3> enemies, std::uint32_t seed,
                                        const MoveConfig& movement) {
    if (humans.empty())
        return std::nullopt;
    const auto available = [&](glm::vec3 position) {
        for (const auto& enemy : enemies) {
            if (glm::distance(position, enemy) < 1.0f)
                return false;
        }
        return safe_survival_spawn(world, position, humans, movement);
    };
    const std::size_t roll = hash_u32(seed);
    const auto start = markers.empty() ? 0 : roll % markers.size();
    for (std::size_t i = 0; i < markers.size(); ++i) {
        const auto position = markers[(start + i) % markers.size()];
        if (available(position))
            return position;
    }

    // A cell on a pillar can be walkable but strand the last enemy. Sample
    // a human's connected floor, spacing the probes across it to bound work
    // even on a large, completely exposed map.
    const auto origin = nearest_walkable(nav, humans[roll % humans.size()]);
    if (!origin)
        return std::nullopt;
    const auto cells = nav.region_cells(nav.region(*origin));
    if (cells.empty())
        return std::nullopt;
    const auto samples = std::min<std::size_t>(128, cells.size());
    const auto offset = roll % cells.size();
    for (std::size_t i = 0; i < samples; ++i) {
        const auto index = (offset + i * cells.size() / samples) % cells.size();
        const auto cell = nav.cell_at_index(cells[index]);
        const auto position = nav.center_of(cell);
        if (!nav.link_from(cell) && available(position))
            return position;
    }
    return std::nullopt;
}

ReviveResult advance_revive(Downed& down, glm::vec3 position, const Contestants& players,
                            std::array<Interaction, kMaxPlayers>& inputs,
                            std::span<const std::uint8_t> perks) {
    if (down.bleed_ticks == 0)
        return ReviveResult::Waiting;

    // As for a defuse, prefer the existing actor. Another player must
    // start a fresh hold, even on a seamless handoff.
    std::uint8_t actor = kNoPlayer;
    for (std::uint8_t id = 0; id < kMaxPlayers; ++id) {
        const auto& player = players[id];
        if (player.alive && player.team == Team::A && inputs[id].holding() &&
            glm::distance(player.position, position) <= kReviveRadius &&
            (actor == kNoPlayer || id == down.reviver)) {
            actor = id;
        }
    }
    if (actor != down.reviver) {
        down.reviver = actor;
        down.revive_ticks = 0;
    }
    if (actor != kNoPlayer) {
        inputs[actor].use = false;
        const bool relay = actor < perks.size() && has_zombie_perk(perks[actor], ZombiePerk::Relay);
        down.revive_ticks = static_cast<std::uint16_t>(down.revive_ticks + (relay ? 2u : 1u));
        if (down.revive_ticks >= kReviveTicks) {
            down = {};
            return ReviveResult::Revived;
        }
    }
    if (--down.bleed_ticks == 0) {
        down = {};
        return ReviveResult::BledOut;
    }
    return ReviveResult::Waiting;
}

}  // namespace game
