#pragma once

#include <cstddef>
#include <optional>
#include <span>
#include <vector>

#include <glm/glm.hpp>

#include "engine/physics/physics_world.h"

namespace eng {

class Skeleton;

// Maps an animated skin onto the eleven capsules of the humanoid rig.
// An incompatible skeleton can still play its authored death animation.
class RagdollRig {
public:
    static std::optional<RagdollRig> create(const Skeleton& skeleton, const glm::mat4& model,
                                            std::span<const glm::mat4> skin_matrices);
    const RagdollBones& parts() const { return parts_; }

    // Capture the physics frames once, before stepping. A capsule's axis
    // alone does not specify the twist of its attached skin.
    void bind(const RagdollPose& initial);
    // Returns matrices relative to the same model transform passed to create.
    void skin(const RagdollPose& pose, std::span<glm::mat4> out) const;

private:
    struct Binding {
        std::size_t part;
        glm::mat4 transform;
    };
    std::vector<Binding> bindings_;
    RagdollBones parts_{};
    glm::mat4 inverse_model_{1.0f};
};

}  // namespace eng
