#include "engine/animation/skeleton.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <numbers>
#include <string_view>
#include <utility>
#include <vector>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <glm/gtc/matrix_transform.hpp>

#include "engine/animation/ragdoll_rig.h"
#include "engine/assets/asset_cache.h"
#include "engine/assets/paths.h"
#include "engine/physics/character_controller.h"
#include "game/client/character_animation.h"
#include "game/shared/hitscan.h"

namespace {

using Catch::Approx;

const eng::GltfModel* load_character() {
    static eng::AssetCache cache{*eng::find_assets_root()};
    return cache.model("models/character.glb");
}

// A two-joint chain built by hand: root at the origin, child 1 m above it.
// Small enough that every expected matrix can be reasoned about directly.
eng::GltfModel two_joint_model() {
    eng::GltfModel model;

    eng::GltfNode root;
    root.name = "root";
    root.translation = {0.0f, 0.0f, 0.0f};
    root.children = {1};

    eng::GltfNode child;
    child.name = "child";
    child.translation = {0.0f, 1.0f, 0.0f};
    child.parent = 0;

    model.nodes = {root, child};

    eng::GltfSkin skin;
    skin.name = "test";
    skin.joints = {0, 1};
    // Inverse of each joint's rest-pose world transform.
    skin.inverse_bind_matrices = {
        glm::mat4{1.0f},
        glm::translate(glm::mat4{1.0f}, {0.0f, -1.0f, 0.0f}),
    };
    model.skins = {skin};
    return model;
}

glm::vec3 transform_point(const glm::mat4& matrix, const glm::vec3& point) {
    return glm::vec3(matrix * glm::vec4(point, 1.0f));
}

TEST_CASE("a skeleton is built from a skin with parents preceding children", "[skeleton]") {
    const eng::GltfModel model = two_joint_model();
    const auto skeleton = eng::Skeleton::from_gltf(model, model.skins[0]);
    REQUIRE(skeleton.has_value());

    CHECK(skeleton->joint_count() == 2);
    CHECK(skeleton->joints()[0].parent == -1);
    CHECK(skeleton->joints()[1].parent == 0);
    CHECK(skeleton->find("child") == 1);
    CHECK(skeleton->find("nonexistent") == -1);
}

TEST_CASE("the rest pose leaves vertices where they were authored", "[skeleton]") {
    // world * inverse_bind is the identity in the rest pose, by definition.
    // If it is not, every skinned mesh renders mangled before any animation
    // has even been applied -- the single most useful invariant here.
    const eng::GltfModel model = two_joint_model();
    const auto skeleton = eng::Skeleton::from_gltf(model, model.skins[0]);
    REQUIRE(skeleton.has_value());

    std::vector<glm::mat4> matrices;
    skeleton->rest_pose(matrices);
    REQUIRE(matrices.size() == 2);

    for (const glm::mat4& matrix : matrices) {
        for (int column = 0; column < 4; ++column) {
            for (int row = 0; row < 4; ++row) {
                CHECK(matrix[column][row] == Approx(glm::mat4{1.0f}[column][row]).margin(1e-5f));
            }
        }
    }
}

TEST_CASE("rotating a parent carries the child with it", "[skeleton]") {
    const eng::GltfModel model = two_joint_model();
    const auto skeleton = eng::Skeleton::from_gltf(model, model.skins[0]);
    REQUIRE(skeleton.has_value());

    // Start from the rest pose, not a zeroed one: Pose::resize() would put
    // the child's translation at 0 and collapse it onto the root.
    eng::Pose pose;
    skeleton->rest_pose(pose);
    // 90 degrees about +Z turns +Y into -X.
    pose.rotations[0] =
        glm::angleAxis(std::numbers::pi_v<float> * 0.5f, glm::vec3{0.0f, 0.0f, 1.0f});

    std::vector<glm::mat4> matrices;
    eng::pose_to_joint_matrices(*skeleton, pose, matrices);
    REQUIRE(matrices.size() == 2);

    // A vertex bound to the child at its rest position (0,1,0) should swing
    // to (-1,0,0). This is the test that catches a transposed matrix or a
    // parent/child multiplication in the wrong order.
    const glm::vec3 moved = transform_point(matrices[1], {0.0f, 1.0f, 0.0f});
    CHECK(moved.x == Approx(-1.0f).margin(1e-5f));
    CHECK(moved.y == Approx(0.0f).margin(1e-5f));
    CHECK(moved.z == Approx(0.0f).margin(1e-5f));

    // The root itself does not move a vertex at the origin.
    const glm::vec3 at_root = transform_point(matrices[0], {0.0f, 0.0f, 0.0f});
    CHECK(glm::length(at_root) == Approx(0.0f).margin(1e-5f));
}

TEST_CASE("clip sampling interpolates and respects looping", "[skeleton]") {
    const eng::GltfModel model = two_joint_model();
    const auto skeleton = eng::Skeleton::from_gltf(model, model.skins[0]);
    REQUIRE(skeleton.has_value());

    // Rotate the root from 0 to 90 degrees over one second.
    eng::AnimationClip clip;
    clip.name = "turn";
    clip.duration_seconds = 1.0f;
    eng::AnimationClip::Channel channel;
    channel.joint = 0;
    channel.path = eng::GltfAnimationPath::Rotation;
    channel.times = {0.0f, 1.0f};
    const glm::quat start{1.0f, 0.0f, 0.0f, 0.0f};
    const glm::quat end =
        glm::angleAxis(std::numbers::pi_v<float> * 0.5f, glm::vec3{0.0f, 0.0f, 1.0f});
    channel.values = {{start.x, start.y, start.z, start.w}, {end.x, end.y, end.z, end.w}};
    clip.channels = {channel};

    eng::Pose pose;
    eng::sample_clip(*skeleton, clip, 0.0f, false, pose);
    CHECK(glm::angle(pose.rotations[0]) == Approx(0.0f).margin(1e-4f));

    eng::sample_clip(*skeleton, clip, 0.5f, false, pose);
    CHECK(glm::angle(pose.rotations[0]) == Approx(std::numbers::pi_v<float> * 0.25f).margin(1e-3f));

    eng::sample_clip(*skeleton, clip, 1.0f, false, pose);
    CHECK(glm::angle(pose.rotations[0]) == Approx(std::numbers::pi_v<float> * 0.5f).margin(1e-4f));

    // Past the end without looping clamps to the last keyframe.
    eng::sample_clip(*skeleton, clip, 7.5f, false, pose);
    CHECK(glm::angle(pose.rotations[0]) == Approx(std::numbers::pi_v<float> * 0.5f).margin(1e-4f));

    // Looping wraps: 1.5 s is the same as 0.5 s.
    eng::Pose looped;
    eng::sample_clip(*skeleton, clip, 1.5f, true, looped);
    CHECK(glm::angle(looped.rotations[0]) ==
          Approx(std::numbers::pi_v<float> * 0.25f).margin(1e-3f));

    // And a negative time wraps forwards, not into a clamp at zero.
    eng::sample_clip(*skeleton, clip, -0.5f, true, looped);
    CHECK(glm::angle(looped.rotations[0]) ==
          Approx(std::numbers::pi_v<float> * 0.25f).margin(1e-3f));
}

TEST_CASE("joints a clip does not animate keep their rest transform", "[skeleton]") {
    const eng::GltfModel model = two_joint_model();
    const auto skeleton = eng::Skeleton::from_gltf(model, model.skins[0]);
    REQUIRE(skeleton.has_value());

    eng::AnimationClip empty;
    empty.name = "nothing";
    empty.duration_seconds = 1.0f;

    eng::Pose pose;
    eng::sample_clip(*skeleton, empty, 0.4f, true, pose);
    // The child must still be 1 m up, not collapsed onto the root.
    CHECK(pose.translations[1].y == Approx(1.0f));

    std::vector<glm::mat4> matrices;
    eng::pose_to_joint_matrices(*skeleton, pose, matrices);
    const glm::vec3 unmoved = transform_point(matrices[1], {0.0f, 1.0f, 0.0f});
    CHECK(unmoved.y == Approx(1.0f).margin(1e-5f));
}

TEST_CASE("pose blending takes the short way round", "[skeleton]") {
    eng::Pose a;
    eng::Pose b;
    a.resize(1);
    b.resize(1);
    a.rotations[0] = glm::angleAxis(-0.4f, glm::vec3{0.0f, 1.0f, 0.0f});
    b.rotations[0] = glm::angleAxis(0.4f, glm::vec3{0.0f, 1.0f, 0.0f});
    a.translations[0] = {0.0f, 0.0f, 0.0f};
    b.translations[0] = {2.0f, 0.0f, 0.0f};

    eng::Pose out;
    eng::blend_poses(a, b, 0.5f, out);
    // Halfway between -0.4 and +0.4 rad is 0, and the quaternion must stay
    // unit length -- a naive component mix would not.
    CHECK(glm::angle(out.rotations[0]) == Approx(0.0f).margin(1e-3f));
    CHECK(glm::length(out.rotations[0]) == Approx(1.0f).margin(1e-5f));
    CHECK(out.translations[0].x == Approx(1.0f));

    // The endpoints are exact, and weights outside [0,1] clamp.
    eng::blend_poses(a, b, 0.0f, out);
    CHECK(out.translations[0].x == Approx(0.0f));
    eng::blend_poses(a, b, 1.0f, out);
    CHECK(out.translations[0].x == Approx(2.0f));
    eng::blend_poses(a, b, 5.0f, out);
    CHECK(out.translations[0].x == Approx(2.0f));
    eng::blend_poses(a, b, -5.0f, out);
    CHECK(out.translations[0].x == Approx(0.0f));
}

TEST_CASE("a malformed skin is rejected rather than silently posed", "[skeleton]") {
    eng::GltfModel model = two_joint_model();

    eng::GltfSkin no_joints = model.skins[0];
    no_joints.joints.clear();
    no_joints.inverse_bind_matrices.clear();
    CHECK_FALSE(eng::Skeleton::from_gltf(model, no_joints).has_value());

    eng::GltfSkin mismatched = model.skins[0];
    mismatched.inverse_bind_matrices.pop_back();
    CHECK_FALSE(eng::Skeleton::from_gltf(model, mismatched).has_value());

    eng::GltfSkin out_of_range = model.skins[0];
    out_of_range.joints[1] = 99;
    CHECK_FALSE(eng::Skeleton::from_gltf(model, out_of_range).has_value());

    // Child listed before its parent: pose_to_joint_matrices walks forwards
    // once, so this ordering would read a stale parent matrix.
    eng::GltfSkin reversed = model.skins[0];
    reversed.joints = {1, 0};
    std::reverse(reversed.inverse_bind_matrices.begin(), reversed.inverse_bind_matrices.end());
    CHECK_FALSE(eng::Skeleton::from_gltf(model, reversed).has_value());
}

// --- the real asset --------------------------------------------------------

struct Character {
    const eng::GltfModel* model = load_character();
    eng::Skeleton skeleton;
    std::vector<eng::AnimationClip> clips;

    Character() {
        REQUIRE(model);
        REQUIRE(model->skins.size() == 1);
        const auto rig = eng::Skeleton::from_gltf(*model, model->skins.front());
        REQUIRE(rig);
        skeleton = *rig;
        clips = eng::build_clips(*model, skeleton);
    }

    std::size_t joint(std::string_view name) const {
        INFO(name);
        const auto index = skeleton.find(name);
        REQUIRE(index >= 0);
        return static_cast<std::size_t>(index);
    }

    const eng::AnimationClip& clip(std::string_view name) const {
        INFO(name);
        const auto* result = eng::find_clip(clips, name);
        REQUIRE(result);
        return *result;
    }

    // Match the four-way blend in the skinning shader. Both the team
    // colours and the untinted primitives are part of the silhouette.
    template <typename Visitor>
    void vertices(const std::vector<glm::mat4>& matrices, Visitor visit) const {
        for (const auto& mesh : model->meshes) {
            for (const auto& part : mesh.primitives) {
                for (const auto& vertex : part.mesh.vertices) {
                    glm::vec3 point{0.0f};
                    for (int i = 0; i < 4; ++i) {
                        if (vertex.weights[i] > 0.0f) {
                            point +=
                                vertex.weights[i] *
                                transform_point(matrices.at(vertex.joints[i]), vertex.position);
                        }
                    }
                    visit(vertex, point);
                }
            }
        }
    }
};

TEST_CASE_METHOD(Character, "all character primitives fit the joint texture and blend weights",
                 "[skeleton]") {
    const auto count = skeleton.joint_count();
    REQUIRE(count <= game::kMaxCharacterJoints);
    CHECK(model->skins[0].inverse_bind_matrices.size() == count);
    std::size_t blended = 0;
    std::size_t parts = 0;
    for (const auto& mesh : model->meshes) {
        for (const auto& part : mesh.primitives) {
            ++parts;
            REQUIRE_FALSE(part.mesh.vertices.empty());
            for (const auto& vertex : part.mesh.vertices) {
                REQUIRE(vertex.skinned());
                float sum = 0.0f;
                int influences = 0;
                for (int i = 0; i < 4; ++i) {
                    REQUIRE(vertex.joints[i] < count);
                    sum += vertex.weights[i];
                    if (vertex.weights[i] > 0.01f)
                        ++influences;
                }
                CHECK(sum == Approx(1.0f).margin(1e-4f));
                if (influences > 1)
                    ++blended;
            }
        }
    }
    CHECK(parts >= 2);
    CHECK(blended > 0);
}

TEST_CASE_METHOD(Character, "the character's rest pose is the identity", "[skeleton]") {
    std::vector<glm::mat4> matrices;
    skeleton.rest_pose(matrices);
    REQUIRE(matrices.size() == skeleton.joint_count());
    for (const auto& matrix : matrices) {
        for (int column = 0; column < 4; ++column)
            CHECK(glm::distance(matrix[column], glm::mat4{1.0f}[column]) < 1e-4f);
    }
}

TEST_CASE_METHOD(Character, "standing feet, body and head line up with the server hit volume",
                 "[skeleton]") {
    const eng::CharacterConfig config;
    const auto head = joint("head");
    std::vector<glm::mat4> matrices;
    skeleton.rest_pose(matrices);
    const auto& idle = clip("idle");
    const std::array boots{joint("foot_l"), joint("foot_r"), joint("toes_l"), joint("toes_r")};
    for (int frame = -1; frame < 8; ++frame) {
        CAPTURE(frame);
        if (frame >= 0) {
            eng::Pose pose;
            eng::sample_clip(skeleton, idle,
                             idle.duration_seconds * static_cast<float>(frame) / 8.0f, true, pose);
            eng::pose_to_joint_matrices(skeleton, pose, matrices);
        }
        glm::vec3 hood_min{10.0f}, hood_max{-10.0f};
        float foot = 10.0f;
        float extent = 0.0f;
        float radius = 0.0f;
        vertices(matrices, [&](const eng::Vertex& vertex, glm::vec3 p) {
            const float axis = glm::clamp(p.y, config.radius, config.height - config.radius);
            // Shoe soles are flat on the floor while the capsule's base is
            // rounded. Test foot contact and lateral coverage separately.
            foot = std::min(foot, p.y);
            radius = std::max(radius, glm::length(glm::vec2{p.x, p.z}));
            bool boot = false;
            for (int i = 0; i < 4; ++i) {
                if (vertex.weights[i] > 0.0f &&
                    std::find(boots.begin(), boots.end(), vertex.joints[i]) != boots.end())
                    boot = true;
                if (vertex.joints[i] == head && vertex.weights[i] >= 0.5f) {
                    hood_min = glm::min(hood_min, p);
                    hood_max = glm::max(hood_max, p);
                }
            }
            if (!boot)
                extent = std::max(extent, glm::distance(p, glm::vec3{0, axis, 0}));
        });
        CHECK(foot == Approx(0.0f).margin(0.01f));
        CHECK(radius <= config.radius);
        CHECK(extent <= config.radius);
        const auto centre = 0.5f * (hood_min + hood_max);
        REQUIRE(centre.y >= 1.55f);
        const glm::vec3 eye = centre + glm::vec3{0, 0, 5};
        const glm::vec3 forward{0, 0, -1};
        const glm::vec3 feet{0.0f};
        const auto hit =
            game::ray_vertical_capsule(eye, forward, feet, config.radius, config.height);
        REQUIRE(hit);
        CHECK(game::classify_hit_zone(eye + *hit * forward, eye, forward, feet, config.radius,
                                      config.height) == game::HitZone::Head);
    }
}

TEST_CASE_METHOD(Character, "the character's clips retarget onto the skeleton", "[skeleton]") {
    for (const char* name : {"idle", "run", "sprint", "strafe_right", "strafe_left", "crouch_idle",
                             "crouch_move", "jump", "land", "death"}) {
        CAPTURE(name);
        const auto& motion = clip(name);
        CHECK(motion.duration_seconds > 0.0f);
        REQUIRE_FALSE(motion.channels.empty());
        for (const auto& channel : motion.channels) {
            CHECK(channel.joint >= 0);
            CHECK(static_cast<std::size_t>(channel.joint) < skeleton.joint_count());
            CHECK_FALSE(channel.times.empty());
            CHECK(channel.times.size() == channel.values.size());
        }
    }
    CHECK_FALSE(eng::find_clip(clips, "cartwheel"));
}

TEST_CASE_METHOD(Character, "running and sprinting move the legs and loop cleanly", "[skeleton]") {
    const auto thigh = joint("leg_l_upper");
    for (const char* name : {"run", "sprint"}) {
        CAPTURE(name);
        const auto& motion = clip(name);
        eng::Pose pose;
        eng::sample_clip(skeleton, motion, 0.0f, true, pose);
        const auto start = pose.rotations[thigh];
        float least_similarity = 1.0f;
        for (int step = 1; step <= 20; ++step) {
            const float time = motion.duration_seconds * static_cast<float>(step) / 20.0f;
            eng::sample_clip(skeleton, motion, time, true, pose);
            least_similarity =
                std::min(least_similarity, std::abs(glm::dot(start, pose.rotations[thigh])));
            std::vector<glm::mat4> matrices;
            eng::pose_to_joint_matrices(skeleton, pose, matrices);
            for (const auto& matrix : matrices)
                CHECK(std::isfinite(glm::length(matrix[3])));
        }
        CHECK(least_similarity < 0.99f);
        CHECK(std::abs(glm::dot(start, pose.rotations[thigh])) == Approx(1.0f).margin(1e-4f));
    }
}

TEST_CASE_METHOD(Character, "the stances that lower the body keep it out of the floor",
                 "[skeleton]") {
    for (const char* name :
         {"crouch_idle", "crouch_move", "strafe_right", "strafe_left", "land", "death"}) {
        const auto& motion = clip(name);
        eng::Pose pose;
        std::vector<glm::mat4> matrices;
        for (int step = 0; step <= 20; ++step) {
            const float time = motion.duration_seconds * static_cast<float>(step) / 20.0f;
            eng::sample_clip(skeleton, motion, time, false, pose);
            eng::pose_to_joint_matrices(skeleton, pose, matrices);
            float lowest = 10.0f;
            vertices(matrices, [&](const auto&, glm::vec3 p) { lowest = std::min(lowest, p.y); });
            CAPTURE(name, time);
            CHECK(lowest > -0.01f);
        }
    }
}

TEST_CASE_METHOD(Character, "the death clip is a one-shot that settles", "[skeleton]") {
    const auto& death = clip("death");
    const auto hips = joint("hips");
    eng::Pose pose;
    eng::sample_clip(skeleton, death, 0.0f, false, pose);
    const glm::vec3 upright = pose.translations[hips];
    eng::sample_clip(skeleton, death, death.duration_seconds, false, pose);
    const glm::vec3 fallen = pose.translations[hips];
    CHECK(fallen.y < upright.y - 0.4f);
    eng::sample_clip(skeleton, death, death.duration_seconds * 10.0f, false, pose);
    CHECK(glm::length(pose.translations[hips] - fallen) == Approx(0.0f).margin(1e-5f));
}

TEST_CASE_METHOD(Character, "the chest leans into each side-step", "[skeleton]") {
    const auto chest = joint("chest");
    const auto lean = [&](std::string_view name) {
        eng::Pose pose;
        eng::sample_clip(skeleton, clip(name), 0.2f, true, pose);
        std::vector<glm::mat4> matrices;
        eng::pose_to_joint_matrices(skeleton, pose, matrices);
        return matrices[chest][1].x;
    };
    CHECK(lean("strafe_right") > 0.01f);
    CHECK(lean("strafe_left") < -0.01f);
}

TEST_CASE_METHOD(Character, "the upper body and weapon track aim without moving the feet",
                 "[skeleton][client]") {
    game::CharacterAnimator animator{skeleton, clips};
    REQUIRE(animator.valid());
    const auto foot = joint("foot_r");
    const auto chest = joint("chest");
    const auto head = joint("head");
    game::CharacterAnimation state;
    std::vector<glm::mat4> pool;
    glm::mat4 level{1.0f};
    CHECK(animator(state, pool, level) == 0);
    CHECK(level[3].x > 0.0f);
    CHECK(level[3].y > 1.0f);
    CHECK(level[3].z < 0.0f);
    for (float pitch : {0.5f, -0.5f}) {
        const auto offset = pool.size();
        game::CharacterMotion motion;
        motion.pitch = pitch;
        game::update_character_animation(state, motion, 5.0f, 0.0f);
        glm::mat4 grip{1.0f};
        CHECK(animator(state, pool, grip) == static_cast<int>(offset));
        REQUIRE(pool.size() == offset + skeleton.joint_count());
        CHECK(glm::distance(-glm::vec3{grip[2]}, game::view_direction(0, pitch)) < 0.001f);
        CHECK((grip[3].y - level[3].y) * pitch > 0.0f);
        CHECK((pool[chest][2].y - pool[offset + chest][2].y) * pitch > 0.0f);
        CHECK((pool[head][2].y - pool[offset + head][2].y) * pitch > 0.0f);
        CHECK(pool[foot] == pool[offset + foot]);
    }
}

TEST_CASE_METHOD(Character, "sprint gets its own stride and a smaller clip bank still animates",
                 "[skeleton][client]") {
    game::CharacterAnimation moving;
    game::CharacterMotion motion;
    motion.velocity.z = -5.0f;
    motion.sprinting = true;
    game::update_character_animation(moving, motion, 5.0f, 0.15f);
    REQUIRE(moving.sprint_weight == 1.0f);
    const auto sample = [&](game::CharacterAnimator& animator) {
        std::vector<glm::mat4> matrices;
        glm::mat4 grip{1.0f};
        animator(moving, matrices, grip);
        return matrices;
    };
    game::CharacterAnimator full{skeleton, clips};
    REQUIRE(full.valid());
    const auto sprint = sample(full);
    moving.sprint_weight = 0.0f;
    const auto run = sample(full);
    CHECK(glm::distance(run[joint("chest")][1], sprint[joint("chest")][1]) > 0.05f);

    std::vector<eng::AnimationClip> minimum{clip("idle"), clip("run"), clip("death"),
                                            clip("crouch_idle")};
    game::CharacterAnimator fallback{skeleton, minimum};
    REQUIRE(fallback.valid());
    moving.sprint_weight = 1.0f;
    moving.strafe = 0.5f;
    moving.land_time = 0.0f;
    CHECK(sample(fallback) == run);
    moving.sliding = true;
    const auto slide = sample(fallback);
    CHECK(slide[joint("hips")][3].y < run[joint("hips")][3].y);
    moving.sliding = false;
    moving.airborne = true;
    CHECK(sample(fallback).size() == skeleton.joint_count());
    moving.mantling = true;
    CHECK(sample(fallback).size() == skeleton.joint_count());
    game::CharacterAnimator missing{skeleton, {}};
    CHECK_FALSE(missing.valid());
}

TEST_CASE_METHOD(Character, "the ragdoll drives every animated joint and the weapon grip",
                 "[skeleton][ragdoll]") {
    eng::Pose pose;
    eng::sample_clip(skeleton, clip("run"), 0.17f, true, pose);
    std::vector<glm::mat4> animated;
    eng::pose_to_joint_matrices(skeleton, pose, animated);
    const auto world = glm::rotate(glm::translate(glm::mat4{1.0f}, {6.0f, 2.0f, -1.0f}), 0.74f,
                                   glm::vec3{0, 1, 0});
    auto rig = eng::RagdollRig::create(skeleton, world, animated);
    REQUIRE(rig);
    eng::RagdollPose frames;
    for (std::size_t i = 0; i < frames.size(); ++i) {
        const auto& bone = rig->parts()[i];
        REQUIRE(glm::distance(bone.start, bone.end) > 2.0f * bone.radius);
        frames[i] = glm::translate(glm::mat4{1.0f}, 0.5f * (bone.start + bone.end));
    }
    rig->bind(frames);

    // Lift each capsule a distinct amount. Limb order in the skin need
    // not match the order in the physics world.
    for (std::size_t i = 0; i < frames.size(); ++i)
        frames[i][3].y += static_cast<float>(i + 1);
    std::vector<glm::mat4> skinned(animated.size());
    rig->skin(frames, skinned);
    const auto check_part = [&](std::string_view name, std::size_t part) {
        CAPTURE(name, part);
        const auto j = joint(name);
        auto expected = animated[j];
        expected[3].y += static_cast<float>(part + 1);
        for (int column = 0; column < 4; ++column)
            CHECK(glm::distance(skinned[j][column], expected[column]) < 1e-4f);
    };
    constexpr std::array<std::string_view, eng::kRagdollBoneCount> bones{
        "hips",        "chest",       "head",        "arm_l_upper", "arm_l_lower", "arm_r_upper",
        "arm_r_lower", "leg_l_upper", "leg_l_lower", "leg_r_upper", "leg_r_lower"};
    for (std::size_t i = 0; i < bones.size(); ++i)
        check_part(bones[i], i);
    constexpr std::array<std::pair<std::string_view, std::size_t>, 10> helpers{{{"spine", 0},
                                                                                {"wrist_l", 4},
                                                                                {"palm_l", 4},
                                                                                {"wrist_r", 6},
                                                                                {"palm_r", 6},
                                                                                {"hand_r", 6},
                                                                                {"foot_l", 8},
                                                                                {"toes_l", 8},
                                                                                {"foot_r", 10},
                                                                                {"toes_r", 10}}};
    for (const auto& [name, part] : helpers)
        check_part(name, part);
    CHECK(bones.size() + helpers.size() == skeleton.joint_count());
}

TEST_CASE("an incomplete rig falls back to animation", "[skeleton][ragdoll]") {
    const auto model = two_joint_model();
    const auto skeleton = eng::Skeleton::from_gltf(model, model.skins[0]);
    REQUIRE(skeleton);
    std::vector<glm::mat4> matrices;
    skeleton->rest_pose(matrices);
    CHECK_FALSE(eng::RagdollRig::create(*skeleton, glm::mat4{1.0f}, matrices));
}

}  // namespace
