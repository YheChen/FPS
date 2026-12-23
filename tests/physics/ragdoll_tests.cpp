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
#include "engine/rendering/mesh_data.h"
#include "game/client/character_animation.h"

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

TEST_CASE("the kit rig hands an aimed stride to physics without a pop", "[physics][ragdoll]") {
    eng::AssetCache assets{*eng::find_assets_root()};
    const auto* model = assets.model("models/character.glb");
    REQUIRE(model);
    REQUIRE_FALSE(model->skins.empty());
    const auto skeleton = eng::Skeleton::from_gltf(*model, model->skins.front());
    REQUIRE(skeleton);
    const auto clips = eng::build_clips(*model, *skeleton);
    game::CharacterAnimator animator{*skeleton, clips};
    REQUIRE(animator.valid());
    game::CharacterAnimation state;
    state.move_weight = 1.0f;
    state.run_time = 0.17f;
    state.pitch = 0.5f;
    std::vector<glm::mat4> animated;
    glm::mat4 grip{1.0f};
    animator(state, animated, grip);

    eng::PhysicsWorld world;
    const auto origin = glm::translate(glm::mat4{1.0f}, {4.0f, 2.0f, -1.0f});
    auto rig =
        eng::RagdollRig::create(*skeleton, glm::rotate(origin, 1.2f, glm::vec3{0, 1, 0}), animated);
    REQUIRE(rig);
    const auto id = world.add_ragdoll(rig->parts());
    REQUIRE(id);
    const auto initial = world.ragdoll_pose(*id);
    rig->bind(initial);
    std::vector<glm::mat4> skinned(skeleton->joint_count());
    rig->skin(initial, skinned);
    for (std::size_t i = 0; i < skinned.size(); ++i) {
        INFO(skeleton->joints()[i].name);
        for (int column = 0; column < 4; ++column)
            CHECK(glm::distance(skinned[i][column], animated[i][column]) < 1e-4f);
    }
    // The socket, wrist and palm have no bodies of their own. They still
    // follow the forearm in free fall.
    for (int tick = 0; tick < 12; ++tick)
        world.step(1.0f / 60.0f);
    rig->skin(world.ragdoll_pose(*id), skinned);
    CHECK(animator.hand(skinned)[3].y < grip[3].y - 0.1f);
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

TEST_CASE("a player clip supports characters while rays and ragdolls reach the floor below",
          "[physics][ragdoll][clip]") {
    eng::PhysicsWorld world;
    const auto cube = eng::MeshData::unit_cube();
    const auto raised = glm::translate(glm::mat4{1.0f}, {0, 0.9f, 0});
    const auto ground = glm::translate(glm::mat4{1.0f}, {0, -0.5f, 0});
    world.add_static_mesh(cube, glm::scale(raised, {10, 0.2f, 10}), 17, true);
    world.add_static_mesh(cube, glm::scale(ground, {10, 1, 10}), 42);
    world.optimize();

    // Stay clear of the diagonal shared by the two triangles of each face.
    const glm::vec3 start{0.3f, 2, 0};
    const glm::vec3 down{0, -1, 0};
    CHECK_FALSE(world.raycast(start, down, 1.5f));
    CHECK(world.crossings(start, down, 1.5f).empty());
    const auto hit = world.raycast(start, down, 4);
    REQUIRE(hit);
    CHECK(hit->material == 42);
    CHECK(std::abs(hit->distance - 2.0f) < 0.001f);
    const auto faces = world.crossings(start, down, 4);
    REQUIRE(faces.size() == 2);
    CHECK(faces.front().material == 42);
    CHECK(faces.back().material == 42);

    eng::CharacterController controller(world, start);
    CHECK_FALSE(controller.standing_path_clear(world, start, start + down * 1.5f));
    for (int i = 0; i < 30; ++i) {
        controller.set_velocity(down * 3.0f);
        controller.update(world, 1.0f / 60.0f, down * 20.0f);
    }
    controller.refresh_ground(world);
    CHECK(controller.on_ground());
    CHECK(std::abs(controller.position().y - 1.0f) < 0.05f);

    const auto id = world.add_ragdoll(dropped_character(0.35f));
    REQUIRE(id);
    for (int i = 0; i < 180; ++i)
        world.step(1.0f / 60.0f);
    const float hip_height = world.ragdoll_pose(*id).front()[3].y;
    CHECK(hip_height > 0.0f);
    CHECK(hip_height < 0.5f);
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
