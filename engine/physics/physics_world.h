#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include "engine/rendering/mesh_data.h"

// Jolt Physics wrapper. Jolt types never appear in engine public headers
// (pimpl); game and engine code sees only glm math.
//
// Threading: main thread only. Jolt's internal job system is not used
// (JobSystemSingleThreaded) - our worlds are tiny and determinism of a
// single run matters more than parallel stepping.
namespace eng {

// A handle into its original world, valid even while collision is disabled.
enum class StaticBoxId : std::uint32_t {};

struct RayHit {
    glm::vec3 position{0.0f};
    glm::vec3 normal{0.0f, 1.0f, 0.0f};
    float distance = 0.0f;
    std::uint32_t material = 0;
    std::uint32_t tread = 0;  // optional finish for footfalls, zero uses material
};

struct SurfaceCrossing {
    float distance;
    glm::vec3 normal;
    std::uint32_t body;
    std::uint32_t material = 0;
};

// Pelvis, spine, head, left arm, right arm, left leg, right leg. Each limb
// has an upper and a lower capsule, in that order. The start of a segment
// anchors it to its parent, with both endpoints given in world space.
struct RagdollBone {
    int parent = -1;
    glm::vec3 start{};
    glm::vec3 end{};
    float radius = 0.08f;
};
inline constexpr std::size_t kRagdollBoneCount = 11;
inline constexpr std::size_t kMaxRagdolls = 8;
using RagdollBones = std::array<RagdollBone, kRagdollBoneCount>;
using RagdollPose = std::array<glm::mat4, kRagdollBoneCount>;

class PhysicsWorld {
public:
    PhysicsWorld();
    ~PhysicsWorld();
    PhysicsWorld(PhysicsWorld&&) noexcept;
    PhysicsWorld& operator=(PhysicsWorld&&) noexcept;
    PhysicsWorld(const PhysicsWorld&) = delete;
    PhysicsWorld& operator=(const PhysicsWorld&) = delete;

    // Static collision geometry. `transform` is baked into the vertices.
    // The caller's material tag is returned on either side of the mesh.
    // A player clip blocks character controllers only. Map rays, surface
    // crossings and ragdolls pass through it.
    void add_static_mesh(const MeshData& mesh, const glm::mat4& transform,
                         std::uint32_t material = 0, bool player_clip = false,
                         std::uint32_t tread = 0);
    StaticBoxId add_static_box(const glm::vec3& center, const glm::vec3& half_extents);
    StaticBoxId add_static_box(const glm::vec3& center, const glm::vec3& half_extents,
                               const glm::quat& rotation, std::uint32_t material,
                               std::uint32_t tread = 0);
    // Removes or restores collision immediately, including for ray queries.
    // The world keeps the body and its material until destruction.
    void set_static_box_enabled(StaticBoxId box, bool enabled);

    // Map-order slots are local to this world. First use creates the
    // platform with fixed dimensions and material. Subsequent calls set
    // its absolute position, including on prediction rewind.
    void set_platform(std::size_t slot, glm::vec3 center, glm::vec3 half_extents,
                      std::uint32_t material);

    // Call once after all static geometry is added (broadphase rebuild).
    void optimize();

    // `direction` must be normalized. Returns the closest hit within
    // max_distance, or nullopt.
    std::optional<RayHit> raycast(const glm::vec3& from, const glm::vec3& direction,
                                  float max_distance) const;

    // Probe the same geometry as the character controller, including clips,
    // for stance clearance and the slope underfoot.
    std::optional<RayHit> movement_raycast(const glm::vec3& from, const glm::vec3& direction,
                                           float max_distance) const;

    // Both faces, in ray order. The body id pairs surfaces even when
    // different static meshes overlap.
    std::vector<SurfaceCrossing> crossings(glm::vec3 from, glm::vec3 direction,
                                           float max_distance) const;

    // Cosmetic dynamics collide with map geometry and platforms. The world owns
    // each slot until removal. Impulse (N s) is delivered to the torso.
    std::optional<std::size_t> add_ragdoll(const RagdollBones& bones, glm::vec3 velocity = {},
                                           glm::vec3 impulse = {});
    void remove_ragdoll(std::size_t slot);
    // Each matrix takes the capsule's local frame (centre, +Y along the
    // segment) to world space. Save the initial pose for skinning offsets.
    RagdollPose ragdoll_pose(std::size_t slot) const;
    bool ragdoll_active(std::size_t slot) const;

    // Advances dynamic simulation by one fixed step.
    void step(float dt);

    std::size_t body_count() const;

    // Internal access for other engine/physics translation units.
    struct Impl;
    Impl& impl() const { return *impl_; }

private:
    std::unique_ptr<Impl> impl_;
};

}  // namespace eng
