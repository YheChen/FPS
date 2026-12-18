#include "game/shared/hitscan.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <utility>
#include <vector>

#include "engine/assets/surface.h"
#include "engine/physics/character_controller.h"
#include "game/shared/break_collision.h"
#include "game/shared/health.h"
#include "game/shared/map_geometry.h"
#include "game/shared/penetration.h"
#include "game/shared/pickups.h"
#include "game/shared/surface.h"
#include "tests/game/arena_markers.h"
#include "tests/game/boxes.h"

namespace {

using Catch::Approx;

TEST_CASE("ray_sphere hits, misses, and handles inside/behind", "[hitscan]") {
    const glm::vec3 center{0.0f, 0.0f, -10.0f};

    const auto hit = game::ray_sphere({0, 0, 0}, {0, 0, -1}, center, 1.0f);
    REQUIRE(hit.has_value());
    CHECK(*hit == Approx(9.0f));

    CHECK_FALSE(game::ray_sphere({0, 0, 0}, {0, 0, -1}, {5, 0, -10}, 1.0f).has_value());
    CHECK_FALSE(game::ray_sphere({0, 0, 0}, {0, 0, 1}, center, 1.0f).has_value());  // behind

    const auto inside = game::ray_sphere(center, {0, 0, -1}, center, 1.0f);
    REQUIRE(inside.has_value());
    CHECK(*inside == 0.0f);
}

TEST_CASE("ray_vertical_capsule hits the cylinder wall", "[hitscan]") {
    // Capsule: feet at origin, radius 0.4, height 1.8.
    const auto hit =
        game::ray_vertical_capsule({-5.0f, 0.9f, 0.0f}, {1, 0, 0}, {0, 0, 0}, 0.4f, 1.8f);
    REQUIRE(hit.has_value());
    CHECK(*hit == Approx(4.6f).margin(1e-3f));
}

TEST_CASE("ray_vertical_capsule hits the top cap and misses above it", "[hitscan]") {
    // Straight down onto the head: top cap sphere center y=1.4, radius 0.4.
    const auto head =
        game::ray_vertical_capsule({0.0f, 5.0f, 0.0f}, {0, -1, 0}, {0, 0, 0}, 0.4f, 1.8f);
    REQUIRE(head.has_value());
    CHECK(*head == Approx(5.0f - 1.8f).margin(1e-3f));

    // A ray passing 0.5 m above the head misses.
    const auto above =
        game::ray_vertical_capsule({-5.0f, 2.3f, 0.0f}, {1, 0, 0}, {0, 0, 0}, 0.4f, 1.8f);
    CHECK_FALSE(above.has_value());
}

TEST_CASE("ray_vertical_capsule respects horizontal offset", "[hitscan]") {
    // Ray offset 0.3 in z still clips the r=0.4 capsule; 0.5 misses.
    CHECK(game::ray_vertical_capsule({-5.0f, 0.9f, 0.3f}, {1, 0, 0}, {0, 0, 0}, 0.4f, 1.8f)
              .has_value());
    CHECK_FALSE(game::ray_vertical_capsule({-5.0f, 0.9f, 0.5f}, {1, 0, 0}, {0, 0, 0}, 0.4f, 1.8f)
                    .has_value());
}

TEST_CASE("view_direction matches the camera convention", "[hitscan]") {
    const glm::vec3 ahead = game::view_direction(0.0f, 0.0f);
    CHECK(ahead.x == Approx(0.0f).margin(1e-6f));
    CHECK(ahead.z == Approx(-1.0f));

    const glm::vec3 right = game::view_direction(glm::radians(90.0f), 0.0f);
    CHECK(right.x == Approx(1.0f));

    const glm::vec3 up45 = game::view_direction(0.0f, glm::radians(45.0f));
    CHECK(up45.y == Approx(std::sin(glm::radians(45.0f))));
}

TEST_CASE("damage and death transitions", "[health]") {
    game::Health health{50.0f, 50.0f};
    CHECK_FALSE(game::apply_damage(health, 20.0f));  // 30 left
    CHECK_FALSE(game::apply_damage(health, 20.0f));  // 10 left
    CHECK(health.alive());
    CHECK(game::apply_damage(health, 25.0f));  // dies exactly once
    CHECK_FALSE(health.alive());
    CHECK(health.current == 0.0f);
    CHECK_FALSE(game::apply_damage(health, 25.0f));  // dead stays dead
    game::reset_health(health);
    CHECK(health.alive());
    CHECK(health.current == 50.0f);
}

TEST_CASE("armor splits body damage, partially protects the head and cannot overdraw",
          "[health][armor]") {
    game::Health health{100, 100, 40};
    CHECK_FALSE(game::apply_damage(health, 40));
    CHECK(health.current == 80.0f);
    CHECK(health.armor == 20.0f);
    CHECK_FALSE(game::apply_damage(health, 40, game::HitZone::Head));
    CHECK(health.current == 50.0f);
    CHECK(health.armor == 10.0f);
    CHECK_FALSE(game::apply_damage(health, 35, game::HitZone::Leg));
    CHECK(health.current == 25.0f);
    CHECK(health.armor == 0.0f);
    CHECK(game::apply_damage(health, 25));
    game::reset_health(health);
    CHECK(health.current == 100.0f);
    CHECK(health.armor == 0.0f);
}

TEST_CASE("a lethal hit discards leftover armor for the next life", "[health][armor]") {
    game::Health health{5, 100, 100};
    REQUIRE(game::apply_damage(health, 10));
    CHECK(health.armor == 0.0f);
    health.armor = 20;
    game::reset_health(health);
    CHECK(health.armor == 0.0f);
}

TEST_CASE("health and armor pickups leave a full or dead player alone", "[health][pickup]") {
    game::Health health;
    game::Loadout loadout;
    const auto take = [&](game::PickupKind kind) {
        return game::collect_pickup(kind, health, loadout, {});
    };
    CHECK_FALSE(take(game::PickupKind::SmallHealth));
    CHECK_FALSE(take(game::PickupKind::LargeHealth));
    health.current = 10;
    CHECK(take(game::PickupKind::SmallHealth));
    CHECK(health.current == 35.0f);
    CHECK(take(game::PickupKind::LargeHealth));
    CHECK(health.current == 85.0f);
    CHECK(take(game::PickupKind::SmallHealth));
    CHECK(health.current == health.max);
    CHECK(take(game::PickupKind::Armor));
    CHECK(health.armor == 50.0f);
    health.armor = 90;
    CHECK(take(game::PickupKind::Armor));
    CHECK(health.armor == game::kMaxArmor);
    CHECK_FALSE(take(game::PickupKind::Armor));
    health = {0, 100, 0};
    CHECK_FALSE(take(game::PickupKind::LargeHealth));
    CHECK_FALSE(take(game::PickupKind::Armor));
    CHECK_FALSE(health.alive());
}

TEST_CASE("one ammo pickup tops up every magazine without canceling a cooldown",
          "[weapon][pickup]") {
    game::WeaponConfig rifle;
    game::WeaponConfig shotgun;
    shotgun.magazine_size = 6;
    game::WeaponConfig knife;
    knife.melee = true;
    const game::Arsenal arsenal{{rifle, shotgun, knife}};
    game::Loadout loadout;
    loadout.slot = 1;
    loadout.weapons[0].ammo = 8;
    loadout.weapons[0].cooldown_seconds = 0.25f;
    loadout.weapons[1].reload_remaining_seconds = 0.5f;
    game::Health health;
    CHECK(game::collect_pickup(game::PickupKind::Ammo, health, loadout, arsenal));
    CHECK(loadout.weapons[0].ammo == rifle.magazine_size);
    CHECK(loadout.weapons[0].cooldown_seconds == 0.25f);
    CHECK(loadout.weapons[1].ammo == shotgun.magazine_size);
    CHECK_FALSE(loadout.weapons[1].reloading());
    CHECK(loadout.weapons[2].ammo == 0);
    CHECK(loadout.slot == 1);
    CHECK_FALSE(game::collect_pickup(game::PickupKind::Ammo, health, loadout, arsenal));
}

TEST_CASE("bots route to available supplies they can use on each arena", "[bot][pickup]") {
    for (const auto& markers : {test::arena01_markers(), test::arena02_markers()}) {
        const auto& spawns = markers.pickups;
        std::vector<std::uint16_t> timers(spawns.size());
        const game::Arsenal arsenal{{game::WeaponConfig{}}};
        game::Health health;
        game::Loadout loadout;
        game::reset_loadout(loadout, arsenal);
        const auto goal = [&](glm::vec3 position) {
            return game::pickup_goal(position, health, loadout, arsenal, spawns, timers);
        };
        CHECK_FALSE(goal(spawns[0].position));
        health.current = 30;
        CHECK(goal(spawns[2].position) == spawns[2].position);
        timers[2] = spawns[2].respawn_ticks;
        const auto alternative = goal(spawns[2].position);
        REQUIRE(alternative);
        CHECK(*alternative != spawns[2].position);
        health.current = health.max;
        loadout.weapons[0].ammo = 1;
        CHECK(goal(spawns[6].position) == spawns[6].position);
        timers[6] = spawns[6].respawn_ticks;
        timers[7] = spawns[7].respawn_ticks;
        CHECK_FALSE(goal(spawns[6].position));
    }
}

// The standing player the zone tests shoot at: the character controller's
// real proportions (see engine/physics/character_controller.h).
constexpr float kRadius = 0.4f;
constexpr float kHeight = 1.8f;

// A shot fired horizontally from 5 m away along +X, passing `sideways` metres
// to the side of the target's axis, striking at height `y` above its feet.
game::HitZone zone_of_shot(const glm::vec3& feet, float y, float sideways, float height = kHeight,
                           float radius = kRadius) {
    const glm::vec3 origin{feet.x - 5.0f, feet.y + y, feet.z + sideways};
    const glm::vec3 direction{1.0f, 0.0f, 0.0f};
    // Where that ray meets the near face of the capsule.
    const glm::vec3 impact{feet.x - radius, feet.y + y, feet.z + sideways};
    return game::classify_hit_zone(impact, origin, direction, feet, radius, height);
}

TEST_CASE("hit zones split a capsule into head, torso, arms and legs", "[hitscan]") {
    const glm::vec3 feet{0.0f, 0.0f, 0.0f};

    CHECK(zone_of_shot(feet, 1.70f, 0.0f) == game::HitZone::Head);   // above the neck
    CHECK(zone_of_shot(feet, 1.20f, 0.0f) == game::HitZone::Torso);  // centre mass
    CHECK(zone_of_shot(feet, 0.50f, 0.0f) == game::HitZone::Leg);    // below the hip

    // Chest height, but the ray passes out by the edge of the silhouette.
    CHECK(zone_of_shot(feet, 1.20f, 0.30f) == game::HitZone::Arm);
    CHECK(zone_of_shot(feet, 1.20f, -0.30f) == game::HitZone::Arm);  // and on the other side
    // ...while a shot only slightly off centre is still body.
    CHECK(zone_of_shot(feet, 1.20f, 0.10f) == game::HitZone::Torso);
}

TEST_CASE("a torso shot is not mistaken for an arm", "[hitscan]") {
    // The regression this whole model nearly shipped with: a ray always lands
    // on the capsule's SURFACE, a full radius from the axis. Classifying by
    // the impact point's distance from the axis therefore called every hit an
    // edge graze, and centre-mass shots quietly did limb damage.
    const glm::vec3 feet{0.0f, 0.0f, 0.0f};
    CHECK(zone_of_shot(feet, 1.20f, 0.0f) == game::HitZone::Torso);
    CHECK(zone_of_shot(feet, 1.00f, 0.0f) == game::HitZone::Torso);
    CHECK(zone_of_shot(feet, 1.40f, 0.0f) == game::HitZone::Torso);
}

TEST_CASE("hit zones are relative to the player, not to the world", "[hitscan]") {
    // The same shot against a capsule standing somewhere else entirely must
    // classify the same way, or a zone would depend on where on the map the
    // fight happened.
    const glm::vec3 feet{5.0f, 2.0f, -3.0f};
    CHECK(zone_of_shot(feet, 1.70f, 0.0f) == game::HitZone::Head);
    CHECK(zone_of_shot(feet, 0.50f, 0.0f) == game::HitZone::Leg);
    CHECK(zone_of_shot(feet, 1.20f, 0.30f) == game::HitZone::Arm);
    CHECK(zone_of_shot(feet, 1.20f, 0.00f) == game::HitZone::Torso);
}

TEST_CASE("crouching lowers the head rather than removing it", "[hitscan]") {
    const glm::vec3 feet{0.0f, 0.0f, 0.0f};
    constexpr float kCrouchHeight = 1.2f;

    // A shot that is centre mass on a standing player is a HEAD shot on a
    // crouched one, because the zones are fractions of the capsule actually
    // being shot at. Getting this wrong is how headshots silently stop
    // working the moment someone crouches.
    CHECK(zone_of_shot(feet, 1.1f, 0.0f, kHeight) == game::HitZone::Torso);
    CHECK(zone_of_shot(feet, 1.1f, 0.0f, kCrouchHeight) == game::HitZone::Head);
}

TEST_CASE("hit zone classification survives degenerate input", "[hitscan]") {
    const glm::vec3 feet{0.0f, 0.0f, 0.0f};
    const glm::vec3 origin{-5.0f, 1.2f, 0.0f};
    const glm::vec3 across{1.0f, 0.0f, 0.0f};

    // A zero-height capsule has no meaningful zones and must not divide by it.
    CHECK(game::classify_hit_zone({0.0f, 0.0f, 0.0f}, origin, across, feet, kRadius, 0.0f) ==
          game::HitZone::Torso);
    // A zero radius cannot have an arm band, but still has a head and legs.
    CHECK(zone_of_shot(feet, 1.7f, 0.0f, kHeight, 0.0f) == game::HitZone::Head);
    CHECK(zone_of_shot(feet, 1.2f, 0.9f, kHeight, 0.0f) == game::HitZone::Torso);
    // Points off the ends clamp instead of running off the enum.
    CHECK(zone_of_shot(feet, 99.0f, 0.0f) == game::HitZone::Head);
    CHECK(zone_of_shot(feet, -99.0f, 0.0f) == game::HitZone::Leg);

    // A shot straight down has no lateral offset to measure and must not
    // divide by a zero-length horizontal direction.
    CHECK(game::classify_hit_zone({0.0f, 1.2f, 0.0f}, {0.0f, 9.0f, 0.0f}, {0.0f, -1.0f, 0.0f}, feet,
                                  kRadius, kHeight) == game::HitZone::Torso);
}

TEST_CASE("ray_lateral_offset measures distance from the axis, not along it", "[hitscan]") {
    const glm::vec3 feet{0.0f, 0.0f, 0.0f};
    const glm::vec3 across{1.0f, 0.0f, 0.0f};
    // Straight at the axis from any distance: zero offset either way.
    CHECK(game::ray_lateral_offset({-5.0f, 1.0f, 0.0f}, across, feet) == Approx(0.0f).margin(1e-5));
    CHECK(game::ray_lateral_offset({-50.0f, 1.0f, 0.0f}, across, feet) ==
          Approx(0.0f).margin(1e-5));
    // Offset to the side is that side-step, regardless of range.
    CHECK(game::ray_lateral_offset({-5.0f, 1.0f, 0.25f}, across, feet) == Approx(0.25f));
    CHECK(game::ray_lateral_offset({-5.0f, 1.0f, -0.25f}, across, feet) == Approx(0.25f));
    // An unnormalized direction must not change the answer.
    CHECK(game::ray_lateral_offset({-5.0f, 1.0f, 0.25f}, {7.0f, 0.0f, 0.0f}, feet) ==
          Approx(0.25f));
}

}  // namespace

TEST_CASE("map rays report the surface material at entry and exit", "[hitscan][physics]") {
    eng::PhysicsWorld world;
    const auto panel = test::box({0, 1, -2}, {2, 2, 0.3f});
    const auto wall = test::box({0, 1, -4}, {2, 2, 1});
    world.add_static_mesh(panel.mesh, panel.transform, 42);
    world.add_static_mesh(wall.mesh, wall.transform);
    world.optimize();

    // Aim away from triangle seams so each face contributes a single hit.
    const glm::vec3 eye{0.3f, 1.0f, 0.0f};
    const glm::vec3 aim{0, 0, -1};
    const auto hit = world.raycast(eye, aim, 10.0f);
    REQUIRE(hit.has_value());
    CHECK(hit->material == 42);
    const auto faces = world.crossings(eye, aim, 10.0f);
    REQUIRE(faces.size() == 4);
    CHECK(faces[0].material == hit->material);
    CHECK(faces[1].material == hit->material);
    CHECK(faces[0].normal.z > 0.99f);
    CHECK(faces[1].normal.z < -0.99f);
    CHECK(faces[2].material == 0);
    CHECK(faces[3].material == 0);
}

TEST_CASE("removing and restoring cover updates rays, shots and capsule sweeps immediately",
          "[physics][breakables]") {
    eng::PhysicsWorld world;
    world.add_static_box({0, 1, -9}, {2, 2, 1});
    const game::Breakable pieces[] = {
        {game::BreakKind::Glass, {0, 1, -2}, {2, 2, 0.08f}},
        {game::BreakKind::Crate, {0, 1, -5}, {2, 2, 2}},
    };
    game::BreakCollision collision;
    collision.install(world, pieces);
    world.optimize();
    const glm::vec3 eye{0, 1, 0};
    const glm::vec3 aim{0, 0, -1};
    const glm::vec3 feet{0};
    eng::CharacterController player{world, feet};
    const auto clear = [&] { return player.standing_path_clear(world, feet, {0, 0, -3}); };
    game::WeaponConfig pistol;
    pistol.name = "pistol";
    const auto trace = [&] { return game::trace_shot(world, eye, aim, pistol).distance; };
    const auto front = [&] {
        const auto hit = world.raycast(eye, aim, 10);
        REQUIRE(hit);
        return game::break_index(hit->material);
    };
    const auto on_crate = [&] { return game::surface_underfoot(world, {0, 2, -5}); };
    CHECK(on_crate() == game::FootfallBank::Wood);
    const auto initial = world.crossings(eye, aim, 10);
    REQUIRE(initial.size() == 6);
    CHECK(game::break_index(initial[0].material) == 0u);
    CHECK(initial[1].material == initial[0].material);
    CHECK(game::break_index(initial[2].material) == 1u);
    CHECK(front() == 0u);
    CHECK(trace() == Approx(1.96f));
    CHECK_FALSE(clear());
    const auto rifle = game::trace_shot(world, eye, aim, {});
    REQUIRE(rifle.piece_count == 2);
    CHECK(rifle.pieces[0].id == 0);
    CHECK(rifle.pieces[0].distance == Approx(1.96f));
    CHECK(rifle.pieces[1].id == 1);
    CHECK(rifle.distance == Approx(4.0f));

    collision.apply(world, 1);
    CHECK(front() == 1u);
    CHECK(trace() == Approx(4.0f));
    CHECK(game::trace_shot(world, eye, aim, {}).piece_count == 1);
    CHECK(clear());
    collision.apply(world, 3);
    CHECK_FALSE(front());
    CHECK(on_crate() == game::FootfallBank::Concrete);
    CHECK(trace() == Approx(8.0f));
    CHECK(game::trace_shot(world, eye, aim, {}).piece_count == 0);
    CHECK(world.crossings(eye, aim, 10).size() == 2);

    collision.apply(world, 0);
    collision.apply(world, 0);
    CHECK_FALSE(clear());
    CHECK(front() == 0u);
    CHECK(trace() == Approx(1.96f));
    CHECK(on_crate() == game::FootfallBank::Wood);
    const auto restored = world.crossings(eye, aim, 10);
    REQUIRE(restored.size() == initial.size());
    CHECK(restored.front().body == initial.front().body);
}

TEST_CASE("the last breakable uses the high bit and leaves earlier pieces intact",
          "[physics][breakables]") {
    eng::PhysicsWorld world;
    std::array<game::Breakable, game::kMaxBreakables> pieces{};
    for (std::size_t i = 0; i < pieces.size(); ++i)
        pieces[i] = {game::BreakKind::Glass, {0, 1, static_cast<float>(i) - 64.0f}, {2, 2, 0.1f}};
    game::BreakCollision collision;
    collision.install(world, pieces);
    const auto hit = [&] {
        const auto ray = world.raycast({0, 1, 0}, {0, 0, -1}, 10);
        REQUIRE(ray);
        return game::break_index(ray->material);
    };
    CHECK(hit() == 63u);
    collision.apply(world, std::uint64_t{1} << 63);
    CHECK(hit() == 62u);
    collision.apply(world, 0);
    CHECK(hit() == 63u);
}

TEST_CASE("a shot loses damage after each exit and stops at its surface limit",
          "[hitscan][penetration]") {
    eng::PhysicsWorld world;
    for (int i = 1; i <= 3; ++i) {
        const auto wall = test::box({0, 1, -2.0f * static_cast<float>(i)}, {2, 2, 0.3f});
        world.add_static_mesh(wall.mesh, wall.transform);
    }
    world.optimize();
    game::WeaponConfig gun;
    const auto trace = [&] { return game::trace_shot(world, {0, 1, 0}, {0, 0, -1}, gun); };
    const auto rifle = trace();
    REQUIRE(rifle.count == 1);
    CHECK(rifle.distance == Approx(3.85f).margin(0.001f));
    CHECK(rifle.multiplier(1) == 1.0f);
    CHECK(rifle.multiplier(3) == Approx(0.55f));
    gun.name = "sniper";
    const auto sniper = trace();
    REQUIRE(sniper.count == 2);
    CHECK(sniper.distance == Approx(5.85f).margin(0.001f));
    CHECK(sniper.multiplier(5) == Approx(0.49f));
    gun.melee = true;
    CHECK(trace().count == 0);
    CHECK(trace().distance == Approx(1.85f).margin(0.001f));
    CHECK_FALSE(game::blast_visible(world, {0, 1, 0}, {0, 1, -3}));
    CHECK(game::blast_visible(world, {0, 1, 0}, {0, 1, -1}));
}

TEST_CASE("penetration spends one thickness budget across separate solids",
          "[hitscan][penetration]") {
    eng::PhysicsWorld world;
    world.add_static_box({0, 0, -3}, {2, 2, 0.8f});
    world.add_static_box({0, 0, -6}, {2, 2, 0.8f});
    world.optimize();
    game::WeaponConfig config;
    config.name = "sniper";
    const auto trace = game::trace_shot(world, {0, 0, 0}, {0, 0, -1}, config);
    CHECK(trace.count == 1);
    CHECK(trace.distance == Approx(5.2f).margin(0.01f));
    config.name = "grenade";
    CHECK(game::trace_shot(world, {0, 0, 0}, {0, 0, -1}, config).count == 0);
}

TEST_CASE("each surface scales the thickness a rifle can penetrate", "[hitscan][penetration]") {
    using eng::Surface;
    constexpr std::pair<Surface, float> costs[]{{Surface::Default, 1.0f},   {Surface::Metal, 1.0f},
                                                {Surface::Concrete, 12.0f}, {Surface::Brick, 8.0f},
                                                {Surface::Wood, 0.6f},      {Surface::Glass, 0.2f},
                                                {Surface::Dirt, 2.0f}};
    const game::WeaponConfig rifle;
    for (const auto& [surface, cost] : costs) {
        CAPTURE(surface);
        const auto shoot = [&](float thickness) {
            eng::PhysicsWorld world;
            std::array cover{test::box({0, 1, -5}, {2, 2, thickness})};
            cover[0].surface = surface;
            game::add_map_collision(world, cover);
            return game::trace_shot(world, {0.3f, 1, 0}, {0, 0, -1}, rifle);
        };
        const float limit = 1.3f / cost;
        const auto thin = shoot(limit * 0.95f);
        REQUIRE(thin.count == 1);
        CHECK(thin.distance == rifle.range);
        CHECK(thin.exits[0] == Approx(5.0f + limit * 0.95f * 0.5f).margin(0.001f));
        const auto thick = shoot(limit * 1.05f);
        CHECK(thick.count == 0);
        CHECK(thick.distance == Approx(5.0f - limit * 1.05f * 0.5f).margin(0.001f));
    }
}

TEST_CASE("a sniper spends its remaining budget on the next material", "[hitscan][penetration]") {
    eng::PhysicsWorld world;
    std::array cover{test::box({0, 1, -2}, {2, 2, 0.2f}), test::box({0, 1, -4}, {2, 2, 0.6f})};
    cover[0].surface = eng::Surface::Concrete;
    cover[1].surface = eng::Surface::Glass;
    game::add_map_collision(world, cover);
    game::WeaponConfig sniper;
    sniper.name = "sniper";
    const auto shot = game::trace_shot(world, {0.3f, 1, 0}, {0, 0, -1}, sniper);
    // 0.2 m of concrete spends 2.4 of 2.5. The glass needs another 0.12.
    CHECK(shot.count == 1);
    CHECK(shot.multiplier(2.2f) == Approx(0.7f));
    CHECK(shot.distance == Approx(3.7f).margin(0.001f));
}
