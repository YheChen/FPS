#include "engine/animation/ragdoll_rig.h"

#include <array>
#include <string_view>

#include "engine/animation/skeleton.h"
#include "engine/core/assert.h"

namespace eng {
namespace {

// Capsule order agrees with PhysicsWorld. Non-terminal segments reach
// exactly to the next joint. For the head, forearms and shins the distal
// endpoint is an offset along local Y from tools/gen_character.py.
struct Part {
    std::string_view name;
    int parent;
    float radius;
    float tip_y;
};
constexpr std::array<Part, kRagdollBoneCount> kParts{{
    {"hips", -1, 0.13f, 0.0f},
    {"chest", 0, 0.14f, 0.0f},
    {"head", 1, 0.11f, 0.225f},
    {"arm_l_upper", 1, 0.063f, 0.0f},
    {"arm_l_lower", 3, 0.055f, -0.285f},
    {"arm_r_upper", 1, 0.063f, 0.0f},
    {"arm_r_lower", 5, 0.055f, -0.285f},
    {"leg_l_upper", 0, 0.083f, 0.0f},
    {"leg_l_lower", 7, 0.078f, -0.43f},
    {"leg_r_upper", 0, 0.083f, 0.0f},
    {"leg_r_lower", 9, 0.078f, -0.43f},
}};

}  // namespace

std::optional<RagdollRig> RagdollRig::create(const Skeleton& skeleton, const glm::mat4& model,
                                             std::span<const glm::mat4> skin_matrices) {
    if (skin_matrices.size() != skeleton.joint_count())
        return std::nullopt;
    RagdollRig rig;
    rig.inverse_model_ = glm::inverse(model);
    rig.bindings_.resize(skeleton.joint_count());
    for (std::size_t i = 0; i < kParts.size(); ++i) {
        const Part& part = kParts[i];
        const int joint = skeleton.find(part.name);
        if (joint < 0)
            return std::nullopt;
        const auto j = static_cast<std::size_t>(joint);
        const int expected_parent =
            part.parent < 0 ? -1
                            : skeleton.find(kParts[static_cast<std::size_t>(part.parent)].name);
        if (skeleton.joints()[j].parent != expected_parent)
            return std::nullopt;

        // Skinning matrices already contain the inverse bind. Undo it
        // before reading the pivot and direction of the animated joint.
        const glm::mat4 world_skin = model * skin_matrices[j];
        rig.bindings_[j] = {i, world_skin};
        const glm::mat4 pivot = world_skin * glm::inverse(skeleton.joints()[j].inverse_bind);
        rig.parts_[i] = {part.parent, glm::vec3{pivot[3]},
                         glm::vec3{pivot[3] + part.tip_y * pivot[1]}, part.radius};
    }
    for (std::size_t i = 0; i < kParts.size(); ++i) {
        if (kParts[i].tip_y == 0.0f)
            rig.parts_[i].end = rig.parts_[i + 1].start;
    }

    // The weapon attachment follows the forearm without a twelfth body.
    const int hand = skeleton.find("hand_r");
    if (hand < 0 || skeleton.joint_count() != kParts.size() + 1)
        return std::nullopt;
    const auto h = static_cast<std::size_t>(hand);
    const int forearm = skeleton.find("arm_r_lower");
    if (skeleton.joints()[h].parent != forearm)
        return std::nullopt;
    rig.bindings_[h] = {rig.bindings_[static_cast<std::size_t>(forearm)].part,
                        model * skin_matrices[h]};
    return rig;
}

void RagdollRig::bind(const RagdollPose& initial) {
    for (auto& binding : bindings_)
        binding.transform = glm::inverse(initial[binding.part]) * binding.transform;
}

void RagdollRig::skin(const RagdollPose& pose, std::span<glm::mat4> out) const {
    ENG_ASSERT(out.size() == bindings_.size());
    for (std::size_t i = 0; i < bindings_.size(); ++i) {
        const auto& binding = bindings_[i];
        out[i] = inverse_model_ * pose[binding.part] * binding.transform;
    }
}

}  // namespace eng
