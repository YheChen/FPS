#include "engine/physics/character_controller.h"

#include "engine/physics/physics_internal.h"

#include <Jolt/Physics/Character/CharacterVirtual.h>
#include <Jolt/Physics/Collision/BroadPhase/BroadPhaseLayer.h>
#include <Jolt/Physics/Collision/CollisionCollectorImpl.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Collision/Shape/RotatedTranslatedShape.h>
#include <Jolt/Physics/Collision/ShapeCast.h>

#include <cfloat>

#include "engine/core/assert.h"

namespace eng {

namespace {

// Every controller query sees map geometry, player clips and moving platforms.
const JPH::SpecifiedBroadPhaseLayerFilter kCharacterLayers{phys_internal::bp_layers::kMap};

// Capsule centered at half height, so the character's position is its feet.
JPH::RefConst<JPH::Shape> make_capsule(float height, float radius) {
    const float cylinder_half_height = (height - 2.0f * radius) * 0.5f;
    ENG_ASSERT(cylinder_half_height > 0.0f, "height must exceed twice the radius");
    return JPH::RotatedTranslatedShapeSettings(JPH::Vec3(0.0f, height * 0.5f, 0.0f),
                                               JPH::Quat::sIdentity(),
                                               new JPH::CapsuleShape(cylinder_half_height, radius))
        .Create()
        .Get();
}

}  // namespace

struct CharacterController::Impl {
    JPH::Ref<JPH::CharacterVirtual> character;
    JPH::RefConst<JPH::Shape> standing;
    JPH::RefConst<JPH::Shape> crouching;
};

CharacterController::CharacterController(PhysicsWorld& world, const glm::vec3& feet_position,
                                         const CharacterConfig& config)
    : impl_(std::make_unique<Impl>()), config_(config) {
    impl_->standing = make_capsule(config.height, config.radius);
    impl_->crouching = make_capsule(config.crouch_height, config.radius);
    const JPH::RefConst<JPH::Shape> shape = impl_->standing;

    JPH::CharacterVirtualSettings settings;
    settings.mShape = shape;
    settings.mMaxSlopeAngle = JPH::DegreesToRadians(config.max_slope_degrees);
    // Accept ground contacts on the lower hemisphere.
    settings.mSupportingVolume = JPH::Plane(JPH::Vec3::sAxisY(), -config.radius);

    impl_->character = new JPH::CharacterVirtual(&settings, JPH::RVec3(to_jolt(feet_position)),
                                                 JPH::Quat::sIdentity(), 0, &world.impl().system);
}

CharacterController::~CharacterController() = default;
CharacterController::CharacterController(CharacterController&&) noexcept = default;
CharacterController& CharacterController::operator=(CharacterController&&) noexcept = default;

glm::vec3 CharacterController::position() const {
    return from_jolt(JPH::Vec3(impl_->character->GetPosition()));
}

void CharacterController::set_position(const glm::vec3& feet_position) {
    impl_->character->SetPosition(JPH::RVec3(to_jolt(feet_position)));
}

glm::vec3 CharacterController::velocity() const {
    return from_jolt(impl_->character->GetLinearVelocity());
}

void CharacterController::set_velocity(const glm::vec3& velocity) {
    impl_->character->SetLinearVelocity(to_jolt(velocity));
}

bool CharacterController::on_ground() const {
    return impl_->character->GetGroundState() == JPH::CharacterBase::EGroundState::OnGround;
}

glm::vec3 CharacterController::ground_normal() const {
    return from_jolt(impl_->character->GetGroundNormal());
}

bool CharacterController::standing_path_clear(PhysicsWorld& world, const glm::vec3& from,
                                              const glm::vec3& to) const {
    world.optimize();
    // CharacterVirtual places its shape one padding width above the feet.
    // Match that transform so sliding across the floor remains a clear path.
    const JPH::RVec3 start =
        JPH::RVec3(to_jolt(from)) + JPH::Vec3::sAxisY() * impl_->character->GetCharacterPadding();
    const auto cast =
        JPH::RShapeCast::sFromWorldTransform(impl_->standing.GetPtr(), JPH::Vec3::sReplicate(1.0f),
                                             JPH::RMat44::sTranslation(start), to_jolt(to - from));
    JPH::AnyHitCollisionCollector<JPH::CastShapeCollector> hits;
    world.impl().system.GetNarrowPhaseQuery().CastShape(cast, {}, JPH::RVec3::sZero(), hits,
                                                        kCharacterLayers);
    return !hits.HadHit();
}

void CharacterController::set_crouched(PhysicsWorld& world, bool crouched) {
    if (crouched == crouched_) {
        return;
    }
    world.optimize();
    // FLT_MAX max-penetration: the swap always succeeds. Refusing to stand up
    // under a ceiling is game logic (a headroom check in game/shared), not a
    // physics failure, which keeps this call deterministic.
    impl_->character->SetShape(crouched ? impl_->crouching : impl_->standing, FLT_MAX,
                               kCharacterLayers, {}, {}, {}, world.impl().temp_allocator);
    crouched_ = crouched;
}

void CharacterController::refresh_ground(PhysicsWorld& world) {
    world.optimize();
    impl_->character->RefreshContacts(kCharacterLayers, {}, {}, {}, world.impl().temp_allocator);
}

void CharacterController::update(PhysicsWorld& world, float dt, const glm::vec3& gravity) {
    world.optimize();  // ensure broadphase is valid before queries

    JPH::CharacterVirtual::ExtendedUpdateSettings settings;
    settings.mStickToFloorStepDown = JPH::Vec3(0.0f, -config_.step_height, 0.0f);
    settings.mWalkStairsStepUp = JPH::Vec3(0.0f, config_.step_height, 0.0f);

    impl_->character->ExtendedUpdate(dt, to_jolt(gravity), settings, kCharacterLayers, {}, {}, {},
                                     world.impl().temp_allocator);
}

void CharacterController::update_sliding(PhysicsWorld& world, float dt, const glm::vec3& gravity) {
    world.optimize();
    auto& body = *impl_->character;
    // Jolt normally adds a vertical blocking plane at a steep slope. Relax
    // that limit only for the sweep. Keep near-vertical walls blocking.
    body.SetMaxSlopeAngle(JPH::DegreesToRadians(85.0f));
    body.Update(dt, to_jolt(gravity), kCharacterLayers, {}, {}, {}, world.impl().temp_allocator);
    body.SetMaxSlopeAngle(JPH::DegreesToRadians(config_.max_slope_degrees));

    // Update resolves displacement but leaves the requested velocity intact.
    // Re-query at the final position with ordinary walkability to exclude
    // predictive edge contacts that would kick a rider back at the lip.
    refresh_ground(world);
    auto velocity = body.GetLinearVelocity();
    for (const auto& contact : body.GetActiveContacts()) {
        if (!contact.mHadCollision)
            continue;
        const auto normal = contact.mContactNormal;
        const float incoming = velocity.Dot(normal);
        if (incoming < 0.0f)
            velocity -= incoming * normal;
    }
    body.SetLinearVelocity(velocity);
}

}  // namespace eng
