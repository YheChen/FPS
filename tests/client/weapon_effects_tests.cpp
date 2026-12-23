#include "game/client/weapon_effects.h"

#include <cstddef>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <glm/glm.hpp>

#include "engine/animation/skeleton.h"
#include "engine/assets/asset_cache.h"
#include "engine/assets/paths.h"
#include "game/shared/weapon.h"

TEST_CASE("only hitscan firearms draw bullet effects", "[client][weapon]") {
    game::WeaponConfig weapon;
    CHECK(game::fires_bullets(weapon));
    weapon.melee = true;
    CHECK_FALSE(game::fires_bullets(weapon));
    weapon.melee = false;
    weapon.rocket = true;
    CHECK_FALSE(game::fires_bullets(weapon));
}

TEST_CASE("a stab raises the blade, drives it forward and settles back in the grip",
          "[client][knife]") {
    const auto start = game::stab_pose(0.0f);
    const auto raised = game::stab_pose(0.10f);
    const auto strike = game::stab_pose(0.25f);
    const auto end = game::stab_pose(1.0f);
    CHECK(start.offset == glm::vec3(0.0f));
    CHECK(raised.offset.y > 0.0f);
    CHECK(raised.offset.z < 0.0f);
    CHECK(strike.offset.z > 0.0f);
    CHECK(strike.offset.x < 0.0f);
    CHECK(strike.rotation.x < raised.rotation.x);
    CHECK(end.offset == start.offset);
    CHECK(end.rotation == start.rotation);
}

TEST_CASE("the stab extends the right arm without changing the player's stance",
          "[client][knife]") {
    const auto root = eng::find_assets_root();
    REQUIRE(root);
    eng::AssetCache assets{*root};
    const auto* model = assets.model("models/character.glb");
    REQUIRE(model);
    REQUIRE_FALSE(model->skins.empty());
    const auto skeleton = eng::Skeleton::from_gltf(*model, model->skins.front());
    REQUIRE(skeleton);
    const auto hand = skeleton->find("hand_r");
    REQUIRE(hand >= 0);
    const auto index = static_cast<std::size_t>(hand);
    const auto bind = glm::inverse(skeleton->joints()[index].inverse_bind);
    game::StabArm arm{*skeleton};
    game::WeaponConfig knife;
    knife.melee = true;
    knife.rounds_per_minute = 150.0f;
    game::StabAnimation stab;
    stab.start(knife);
    const auto wrist = [&] {
        eng::Pose pose;
        skeleton->rest_pose(pose);
        const auto rest = pose.rotations;
        arm.apply(pose, stab.progress);
        CHECK(pose.rotations.front() == rest.front());
        std::vector<glm::mat4> matrices;
        eng::pose_to_joint_matrices(*skeleton, pose, matrices);
        return glm::vec3((matrices[index] * bind)[3]);
    };
    const auto start = wrist();
    stab.advance(0.2f);
    const auto strike = wrist();
    CHECK(strike.z < start.z - 0.45f);
    CHECK(strike.y > start.y);
    stab.advance(0.6f);
    CHECK(wrist() == start);

    // A two-handed ready pose adds extra wrist rotations between the
    // forearm and the weapon. A full thrust still points at the target.
    const auto clips = eng::build_clips(*model, *skeleton);
    const auto* idle = eng::find_clip(clips, "idle");
    REQUIRE(idle);
    eng::Pose pose;
    eng::sample_clip(*skeleton, *idle, 0.0f, true, pose);
    arm.apply(pose, 0.25f);
    std::vector<glm::mat4> skin;
    eng::pose_to_joint_matrices(*skeleton, pose, skin);
    const auto grip = skin[index] * bind;
    CHECK(grip[3].z < -0.45f);
    CHECK(grip[2].z > 0.85f);
}
