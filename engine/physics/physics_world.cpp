#include "engine/physics/physics_world.h"

#include "engine/physics/physics_internal.h"

#include <Jolt/Core/Factory.h>
#include <Jolt/Physics/Body/BodyCreationSettings.h>
#include <Jolt/Physics/Body/BodyInterface.h>
#include <Jolt/Physics/Collision/CastResult.h>
#include <Jolt/Physics/Collision/CollisionCollectorImpl.h>
#include <Jolt/Physics/Collision/RayCast.h>
#include <Jolt/Physics/Collision/Shape/BoxShape.h>
#include <Jolt/Physics/Collision/Shape/MeshShape.h>
#include <Jolt/RegisterTypes.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <mutex>
#include <tuple>

#include "engine/core/assert.h"
#include "engine/core/log.h"

namespace eng {

namespace phys_internal {

void ensure_jolt_initialized() {
    static std::once_flag flag;
    std::call_once(flag, [] {
        JPH::RegisterDefaultAllocator();
        JPH::Factory::sInstance = new JPH::Factory();
        JPH::RegisterTypes();
    });
}

}  // namespace phys_internal

using phys_internal::layers::kMoving;
using phys_internal::layers::kNonMoving;

PhysicsWorld::PhysicsWorld() {
    // Jolt's global allocator/factory MUST exist before Impl is constructed:
    // Impl's TempAllocatorImpl allocates through JPH::Allocate.
    phys_internal::ensure_jolt_initialized();
    impl_ = std::make_unique<Impl>();
    constexpr JPH::uint kMaxBodies = 2048;
    constexpr JPH::uint kBodyMutexes = 0;  // default
    constexpr JPH::uint kMaxBodyPairs = 2048;
    constexpr JPH::uint kMaxContacts = 2048;
    impl_->system.Init(kMaxBodies, kBodyMutexes, kMaxBodyPairs, kMaxContacts, impl_->bp_layer_map,
                       impl_->ovb_filter, impl_->olp_filter);
    impl_->system.SetGravity(JPH::Vec3(0.0f, -20.0f, 0.0f));
}

PhysicsWorld::~PhysicsWorld() = default;
PhysicsWorld::PhysicsWorld(PhysicsWorld&&) noexcept = default;
PhysicsWorld& PhysicsWorld::operator=(PhysicsWorld&&) noexcept = default;

void PhysicsWorld::add_static_mesh(const MeshData& mesh, const glm::mat4& transform,
                                   std::uint32_t material, bool player_clip, std::uint32_t tread) {
    ENG_ASSERT(mesh.indices.size() % 3 == 0, "static mesh must be triangles");

    JPH::VertexList vertices;
    vertices.reserve(mesh.vertices.size());
    for (const Vertex& v : mesh.vertices) {
        const glm::vec3 world = glm::vec3(transform * glm::vec4(v.position, 1.0f));
        vertices.push_back(JPH::Float3(world.x, world.y, world.z));
    }

    JPH::IndexedTriangleList triangles;
    triangles.reserve(mesh.indices.size() / 3);
    for (std::size_t i = 0; i + 2 < mesh.indices.size(); i += 3) {
        triangles.push_back(
            JPH::IndexedTriangle(mesh.indices[i], mesh.indices[i + 1], mesh.indices[i + 2]));
    }

    JPH::MeshShapeSettings settings(vertices, triangles);
    const JPH::ShapeSettings::ShapeResult result = settings.Create();
    if (result.HasError()) {
        log::error("Jolt mesh shape creation failed: {}", result.GetError().c_str());
        return;
    }

    JPH::BodyCreationSettings body_settings(
        result.Get(), JPH::RVec3::sZero(), JPH::Quat::sIdentity(), JPH::EMotionType::Static,
        player_clip ? phys_internal::layers::kPlayerClip : kNonMoving);
    // Keep all 32 collision bits intact for rays and both faces of a crossing.
    body_settings.mUserData = material | (static_cast<std::uint64_t>(tread) << 32);
    impl_->system.GetBodyInterface().CreateAndAddBody(body_settings,
                                                      JPH::EActivation::DontActivate);
    impl_->broadphase_dirty = true;
}

StaticBoxId PhysicsWorld::add_static_box(const glm::vec3& center, const glm::vec3& half_extents) {
    return add_static_box(center, half_extents, glm::quat{1.0f, 0.0f, 0.0f, 0.0f}, 0);
}

StaticBoxId PhysicsWorld::add_static_box(const glm::vec3& center, const glm::vec3& half_extents,
                                         const glm::quat& rotation, std::uint32_t material,
                                         std::uint32_t tread) {
    // No bevel: thin floor plates can be smaller than Jolt's default radius,
    // and the contact surface should match the rendered cube right to its edges.
    const JPH::Quat orientation(rotation.x, rotation.y, rotation.z, rotation.w);
    JPH::BodyCreationSettings body_settings(new JPH::BoxShape(to_jolt(half_extents), 0.0f),
                                            JPH::RVec3(to_jolt(center)), orientation,
                                            JPH::EMotionType::Static, kNonMoving);
    body_settings.mUserData = material | (static_cast<std::uint64_t>(tread) << 32);
    const auto id = impl_->system.GetBodyInterface().CreateAndAddBody(
        body_settings, JPH::EActivation::DontActivate);
    impl_->broadphase_dirty = true;
    return static_cast<StaticBoxId>(id.GetIndexAndSequenceNumber());
}

void PhysicsWorld::set_static_box_enabled(StaticBoxId box, bool enabled) {
    const JPH::BodyID id{static_cast<std::uint32_t>(box)};
    auto& bodies = impl_->system.GetBodyInterface();
    if (id.IsInvalid() || bodies.IsAdded(id) == enabled)
        return;
    if (enabled)
        bodies.AddBody(id, JPH::EActivation::DontActivate);
    else
        bodies.RemoveBody(id);
    impl_->broadphase_dirty = true;
}

void PhysicsWorld::set_platform(std::size_t slot, glm::vec3 center, glm::vec3 half_extents,
                                std::uint32_t material) {
    auto& bodies = impl_->system.GetBodyInterface();
    auto& platforms = impl_->platforms;
    const JPH::RVec3 position(to_jolt(center));
    if (slot < platforms.size()) {
        if (!platforms[slot].IsInvalid()) {
            // The simulation carries riders explicitly. Don't integrate
            // any extra motion from the physics world's render-clock step.
            bodies.SetPositionAndRotationWhenChanged(
                platforms[slot], position, JPH::Quat::sIdentity(), JPH::EActivation::DontActivate);
        }
        return;
    }
    ENG_ASSERT(slot == platforms.size(), "platforms must be installed in order");
    JPH::BodyCreationSettings settings(new JPH::BoxShape(to_jolt(half_extents), 0.0f), position,
                                       JPH::Quat::sIdentity(), JPH::EMotionType::Kinematic,
                                       phys_internal::layers::kPlatform);
    settings.mUserData = material;
    platforms.push_back(bodies.CreateAndAddBody(settings, JPH::EActivation::DontActivate));
    impl_->broadphase_dirty = true;
}

void PhysicsWorld::optimize() {
    if (impl_->broadphase_dirty) {
        impl_->system.OptimizeBroadPhase();
        impl_->broadphase_dirty = false;
    }
}

namespace {

std::optional<RayHit> cast_ray(const JPH::PhysicsSystem& system, const glm::vec3& from,
                               const glm::vec3& direction, float max_distance,
                               const JPH::ObjectLayerFilter& layers) {
    ENG_ASSERT(std::abs(glm::length(direction) - 1.0f) < 0.01f,
               "raycast direction must be normalized");

    const JPH::RRayCast ray{JPH::RVec3(to_jolt(from)), to_jolt(direction * max_distance)};
    JPH::RayCastResult result;
    if (!system.GetNarrowPhaseQuery().CastRay(
            ray, result, system.GetDefaultBroadPhaseLayerFilter(kMoving), layers)) {
        return std::nullopt;
    }

    RayHit hit;
    hit.distance = max_distance * result.mFraction;
    hit.position = from + direction * hit.distance;

    const JPH::BodyLockRead lock(system.GetBodyLockInterface(), result.mBodyID);
    if (lock.Succeeded()) {
        const auto tags = lock.GetBody().GetUserData();
        hit.material = static_cast<std::uint32_t>(tags);
        hit.tread = static_cast<std::uint32_t>(tags >> 32);
        hit.normal = from_jolt(lock.GetBody().GetWorldSpaceSurfaceNormal(
            result.mSubShapeID2, ray.GetPointOnRay(result.mFraction)));
    }
    return hit;
}

}  // namespace

std::optional<RayHit> PhysicsWorld::raycast(const glm::vec3& from, const glm::vec3& direction,
                                            float max_distance) const {
    return cast_ray(impl_->system, from, direction, max_distance,
                    impl_->system.GetDefaultLayerFilter(kMoving));
}

std::optional<RayHit> PhysicsWorld::movement_raycast(const glm::vec3& from,
                                                     const glm::vec3& direction,
                                                     float max_distance) const {
    return cast_ray(impl_->system, from, direction, max_distance, {});
}

std::vector<SurfaceCrossing> PhysicsWorld::crossings(glm::vec3 from, glm::vec3 direction,
                                                     float max_distance) const {
    const JPH::RRayCast ray{JPH::RVec3(to_jolt(from)), to_jolt(direction * max_distance)};
    JPH::RayCastSettings settings;
    settings.SetBackFaceMode(JPH::EBackFaceMode::CollideWithBackFaces);
    JPH::AllHitCollisionCollector<JPH::CastRayCollector> hits;
    impl_->system.GetNarrowPhaseQuery().CastRay(
        ray, settings, hits, impl_->system.GetDefaultBroadPhaseLayerFilter(kMoving),
        impl_->system.GetDefaultLayerFilter(kMoving));
    std::vector<SurfaceCrossing> result;
    result.reserve(hits.mHits.size());
    for (const auto& hit : hits.mHits) {
        const JPH::BodyLockRead lock(impl_->system.GetBodyLockInterface(), hit.mBodyID);
        if (lock.Succeeded()) {
            const auto normal = from_jolt(lock.GetBody().GetWorldSpaceSurfaceNormal(
                hit.mSubShapeID2, ray.GetPointOnRay(hit.mFraction)));
            result.push_back({hit.mFraction * max_distance, normal,
                              hit.mBodyID.GetIndexAndSequenceNumber(),
                              static_cast<std::uint32_t>(lock.GetBody().GetUserData())});
        }
    }
    std::sort(result.begin(), result.end(), [](const SurfaceCrossing& a, const SurfaceCrossing& b) {
        return std::tie(a.distance, a.body, a.normal.x, a.normal.y, a.normal.z) <
               std::tie(b.distance, b.body, b.normal.x, b.normal.y, b.normal.z);
    });
    return result;
}

void PhysicsWorld::step(float dt) {
    optimize();
    // Resolve contacts twice per tick so the narrow limb capsules settle
    // without feeding floor corrections back through the chain of joints.
    impl_->system.Update(dt, 2, &impl_->temp_allocator, &impl_->job_system);
}

std::size_t PhysicsWorld::body_count() const {
    return impl_->system.GetNumBodies();
}

}  // namespace eng
