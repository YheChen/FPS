#include "engine/animation/ragdoll_rig.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <string_view>

#include "engine/animation/skeleton.h"
#include "engine/core/assert.h"
#include "engine/core/log.h"

namespace eng {
namespace {

// PhysicsWorld uses this body order. The skin can use a different order
// and contain intermediate spine, wrist, toe and weapon joints. Distal
// markers locate the ends of the limbs where available. Only terminal
// segments have a bind-space offset for skins without a distal marker.
struct Part {
    std::string_view name;
    std::string_view end;
    int parent;
    float radius;
    float tip_y = 0.0f;
};
constexpr std::array<Part, kRagdollBoneCount> kParts{{
    {"hips", "chest", -1, 0.13f},
    {"chest", "head", 0, 0.14f},
    {"head", "", 1, 0.11f, 0.26f},
    {"arm_l_upper", "arm_l_lower", 1, 0.063f},
    {"arm_l_lower", "palm_l", 3, 0.055f, -0.285f},
    {"arm_r_upper", "arm_r_lower", 1, 0.063f},
    {"arm_r_lower", "palm_r", 5, 0.055f, -0.285f},
    {"leg_l_upper", "leg_l_lower", 0, 0.083f},
    {"leg_l_lower", "toes_l", 7, 0.078f, -0.43f},
    {"leg_r_upper", "leg_r_lower", 0, 0.083f},
    {"leg_r_lower", "toes_r", 9, 0.078f, -0.43f},
}};

}  // namespace

std::optional<RagdollRig> RagdollRig::create(const Skeleton& skeleton, const glm::mat4& model,
                                             std::span<const glm::mat4> skin_matrices) {
    if (skin_matrices.size() != skeleton.joint_count()) {
        log::warn("Ragdoll: {} matrices for {} joints", skin_matrices.size(),
                  skeleton.joint_count());
        return std::nullopt;
    }

    RagdollRig rig;
    rig.inverse_model_ = glm::inverse(model);
    rig.bindings_.reserve(skeleton.joint_count());
    for (const auto& skin : skin_matrices)
        rig.bindings_.push_back({kParts.size(), model * skin});

    // Recover joint positions from the animated skin (global * inverse bind).
    const auto pivot = [&](std::size_t joint) {
        const auto bind = glm::inverse(skeleton.joints()[joint].inverse_bind);
        return glm::vec3(rig.bindings_[joint].transform * bind[3]);
    };
    for (std::size_t i = 0; i < kParts.size(); ++i) {
        const auto& part = kParts[i];
        const int joint = skeleton.find(part.name);
        if (joint < 0) {
            log::warn("Ragdoll: missing joint '{}'", part.name);
            return std::nullopt;
        }
        const auto j = static_cast<std::size_t>(joint);
        rig.bindings_[j].part = i;
        const int tip = part.end.empty() ? -1 : skeleton.find(part.end);
        if (tip < 0 && part.tip_y == 0.0f) {
            log::warn("Ragdoll: missing endpoint '{}' for '{}'", part.end, part.name);
            return std::nullopt;
        }
        const auto start = pivot(j);
        const auto end = tip >= 0 ? pivot(static_cast<std::size_t>(tip))
                                  : start + glm::vec3{rig.bindings_[j].transform[1]} * part.tip_y;
        const float length = glm::distance(start, end);
        if (!std::isfinite(length) || length < 0.001f) {
            log::warn("Ragdoll: invalid segment length for '{}'", part.name);
            return std::nullopt;
        }
        rig.parts_[i] = {part.parent, start, end, std::min(part.radius, 0.48f * length)};
    }

    // In skin order each parent is already bound. A helper joint inherits
    // the nearest body, retaining its own animated offset and twist. Check
    // that the limb chains agree with the physical constraint graph.
    for (std::size_t j = 0; j < rig.bindings_.size(); ++j) {
        const auto& joint = skeleton.joints()[j];
        auto& binding = rig.bindings_[j];
        const auto ancestor = joint.parent < 0
                                  ? kParts.size()
                                  : rig.bindings_[static_cast<std::size_t>(joint.parent)].part;
        if (binding.part == kParts.size()) {
            binding.part = ancestor == kParts.size() ? 0u : ancestor;
        } else if (binding.part != 0 &&
                   ancestor != static_cast<std::size_t>(kParts[binding.part].parent)) {
            log::warn("Ragdoll: joint '{}' is outside the expected limb chain", joint.name);
            return std::nullopt;
        }
    }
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
