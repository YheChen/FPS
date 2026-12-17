#include <cmath>
#include <cstddef>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include "engine/animation/ragdoll_rig.h"
#include "engine/animation/skeleton.h"
#include "engine/assets/asset_cache.h"
#include "engine/assets/paths.h"
#include "engine/physics/character_controller.h"
#include "engine/physics/physics_world.h"

namespace {

eng::RagdollBones dropped_character(float tilt = 0.0f) {
    eng::AssetCache assets{*eng::find_assets_root()};
    const auto* model = assets.model("models/character.glb");
    REQUIRE(model);
    REQUIRE_FALSE(model->skins.empty());
    const auto skeleton = eng::Skeleton::from_gltf(*model, model->skins.front());
    REQUIRE(skeleton);
    std::vector<glm::mat4> matrices;
    skeleton->rest_pose(matrices);
    const auto origin = glm::translate(glm::mat4{1.0f}, {0.0f, 2.0f, 0.0f});
    const auto rig =
        eng::RagdollRig::create(*skeleton, glm::rotate(origin, tilt, glm::vec3{1, 0, 0}), matrices);
    REQUIRE(rig);
    return rig->parts();
}

TEST_CASE("a character dropped from two metres settles above the floor within three seconds",
          "[physics][ragdoll]") {
    eng::PhysicsWorld world;
    world.add_static_box({0, -0.5f, 0}, {20, 0.5f, 20});
    // Start off balance so a symmetric bind pose cannot balance on both feet.
    const auto id = world.add_ragdoll(dropped_character(0.35f));
    REQUIRE(id);
    auto start_of_rest = world.ragdoll_pose(*id);
    REQUIRE(start_of_rest.front()[3].y > 2.0f);
    for (int tick = 1; tick <= 180; ++tick) {
        world.step(1.0f / 60.0f);
        const auto pose = world.ragdoll_pose(*id);
        for (const auto& bone : pose) {
            REQUIRE(bone[3].y > 0.0f);
        }
        if (tick == 165)
            start_of_rest = pose;
    }
    const auto at_rest = world.ragdoll_pose(*id);
    CHECK(at_rest.front()[3].y < 0.5f);
    for (std::size_t i = 0; i < at_rest.size(); ++i) {
        CAPTURE(i);
        CHECK(glm::distance(at_rest[i][3], start_of_rest[i][3]) < 0.015f);
    }
}

TEST_CASE("ragdolls follow the killing impulse and stay invisible to map queries",
          "[physics][ragdoll]") {
    eng::PhysicsWorld world;
    const auto bones = dropped_character();
    const auto first = world.add_ragdoll(bones, {0, 0, 2}, {130, 0, 0});
    REQUIRE(first);
    const auto centre = glm::vec3(world.ragdoll_pose(*first)[1][3]);
    const glm::vec3 eye = centre - glm::vec3{0, 0, 1};
    CHECK_FALSE(world.raycast(eye, {0, 0, 1}, 2));
    CHECK(world.crossings(eye, {0, 0, 1}, 2).empty());
    const glm::vec3 feet{0, 2, -1};
    eng::CharacterController controller(world, feet);
    CHECK(controller.standing_path_clear(world, feet, {0, 2, 1}));
    // An overlapping second copy must fall independently of the first.
    const auto second = world.add_ragdoll(bones);
    REQUIRE(second);
    for (int i = 0; i < 6; ++i)
        world.step(1.0f / 60.0f);
    const auto moved = glm::vec3(world.ragdoll_pose(*first)[1][3]) - centre;
    const auto dropped = glm::vec3(world.ragdoll_pose(*second)[1][3]) - centre;
    CHECK(moved.x > 0.02f);
    CHECK(moved.z > 0.10f);
    CHECK(std::abs(dropped.x) < 0.01f);
    CHECK(std::abs(dropped.z) < 0.01f);
    world.remove_ragdoll(*second);
    CHECK_FALSE(world.ragdoll_active(*second));
    CHECK(world.ragdoll_active(*first));
}

TEST_CASE("invalid bones fail before allocating any ragdoll slots", "[physics][ragdoll]") {
    eng::PhysicsWorld world;
    auto bones = dropped_character();
    auto invalid = bones;
    invalid[1].end = invalid[1].start;
    CHECK_FALSE(world.add_ragdoll(invalid));
    for (int i = 0; i < 8; ++i)
        REQUIRE(world.add_ragdoll(bones));
    CHECK_FALSE(world.add_ragdoll(bones));
}

}  // namespace
