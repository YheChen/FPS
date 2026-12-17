#include "engine/physics/physics_world.h"

#include "engine/physics/physics_internal.h"

#include <Jolt/Physics/Body/BodyInterface.h>
#include <Jolt/Physics/Collision/Shape/CapsuleShape.h>
#include <Jolt/Physics/Constraints/SwingTwistConstraint.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <optional>

namespace eng {
namespace {

// The animated pose gives us a neutral frame for the swing cones. Elbows
// and knees have much less play across the body than along their bend.
struct Segment {
    const char* name;
    float kilograms;
    float swing;
    float lateral;
    float twist;
};

constexpr std::array<Segment, kRagdollBoneCount> kSegments{{
    {"pelvis", 13, 0, 0, 0},
    {"spine", 20, 30, 20, 30},
    {"head", 5, 35, 30, 45},
    {"upper_arm_l", 3, 85, 75, 45},
    {"lower_arm_l", 2, 65, 8, 25},
    {"upper_arm_r", 3, 85, 75, 45},
    {"lower_arm_r", 2, 65, 8, 25},
    {"upper_leg_l", 8, 65, 35, 30},
    {"lower_leg_l", 5, 55, 5, 8},
    {"upper_leg_r", 8, 65, 35, 30},
    {"lower_leg_r", 5, 55, 5, 8},
}};

bool finite(glm::vec3 value) {
    return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z);
}

}  // namespace

PhysicsWorld::Impl::~Impl() {
    // Map rotation can discard a whole world while bodies are still moving.
    // Jolt expects constraints to be detached before the last Ref is dropped.
    for (auto& ragdoll : ragdolls) {
        if (ragdoll != nullptr) {
            ragdoll->RemoveFromPhysicsSystem();
        }
    }
}

std::optional<std::size_t> PhysicsWorld::add_ragdoll(const RagdollBones& bones, glm::vec3 velocity,
                                                     glm::vec3 impulse) {
    std::size_t slot = 0;
    while (slot < kMaxRagdolls && impl_->ragdolls[slot] != nullptr) {
        ++slot;
    }
    if (slot == kMaxRagdolls || !finite(velocity) || !finite(impulse)) {
        return std::nullopt;
    }

    JPH::Ref<JPH::RagdollSettings> settings = new JPH::RagdollSettings;
    settings->mSkeleton = new JPH::Skeleton;
    settings->mParts.resize(bones.size());
    const JPH::Vec3 across = to_jolt(bones[7].start - bones[9].start);
    for (std::size_t i = 0; i < bones.size(); ++i) {
        const auto& bone = bones[i];
        const auto& segment = kSegments[i];
        const float length = glm::distance(bone.start, bone.end);
        if (!std::isfinite(length) || length < 0.001f || !std::isfinite(bone.radius) ||
            bone.radius <= 0.0f ||
            (i == 0 ? bone.parent != -1 : bone.parent < 0 || bone.parent >= static_cast<int>(i))) {
            return std::nullopt;
        }

        settings->mSkeleton->AddJoint(segment.name, bone.parent);
        auto& part = settings->mParts[i];
        const JPH::Vec3 axis = to_jolt((bone.end - bone.start) / length);
        part.SetShape(
            new JPH::CapsuleShape(std::max(0.001f, length * 0.5f - bone.radius), bone.radius));
        part.mPosition = JPH::RVec3(to_jolt((bone.start + bone.end) * 0.5f));
        part.mRotation = JPH::Quat::sFromTo(JPH::Vec3::sAxisY(), axis);
        part.mObjectLayer = phys_internal::layers::kMoving;
        part.mMotionType = JPH::EMotionType::Dynamic;
        part.mMotionQuality = JPH::EMotionQuality::LinearCast;
        part.mOverrideMassProperties = JPH::EOverrideMassProperties::CalculateInertia;
        part.mMassPropertiesOverride.mMass = segment.kilograms;
        part.mFriction = 0.8f;
        part.mLinearDamping = 0.75f;
        part.mAngularDamping = 1.0f;

        if (i == 0) {
            continue;
        }
        // Project the hip line onto the plane normal to each limb. For a
        // fully extended arm this degenerates, so use any orthogonal vector.
        const JPH::Vec3 side = across - axis * axis.Dot(across);
        const JPH::Vec3 plane =
            side.LengthSq() > 1.0e-6f ? side.Normalized() : axis.GetNormalizedPerpendicular();
        auto* joint = new JPH::SwingTwistConstraintSettings;
        joint->mPosition1 = joint->mPosition2 = JPH::RVec3(to_jolt(bone.start));
        joint->mTwistAxis1 = joint->mTwistAxis2 = axis;
        joint->mPlaneAxis1 = joint->mPlaneAxis2 = plane;
        joint->mNormalHalfConeAngle = JPH::DegreesToRadians(segment.swing);
        joint->mPlaneHalfConeAngle = JPH::DegreesToRadians(segment.lateral);
        joint->mTwistMaxAngle = JPH::DegreesToRadians(segment.twist);
        joint->mTwistMinAngle = -joint->mTwistMaxAngle;
        joint->mMaxFrictionTorque = 2.0f;
        part.mToParent = joint;
    }

    if (!settings->Stabilize()) {
        return std::nullopt;
    }
    auto& ragdoll = impl_->ragdolls[slot];
    ragdoll =
        settings->CreateRagdoll(static_cast<JPH::CollisionGroup::GroupID>(slot), 0, &impl_->system);
    if (ragdoll == nullptr) {
        return std::nullopt;
    }
    ragdoll->AddToPhysicsSystem(JPH::EActivation::Activate);
    ragdoll->SetLinearVelocity(to_jolt(velocity));
    impl_->system.GetBodyInterface().AddImpulse(ragdoll->GetBodyID(1), to_jolt(impulse));
    return slot;
}

void PhysicsWorld::remove_ragdoll(std::size_t slot) {
    if (slot < kMaxRagdolls && impl_->ragdolls[slot] != nullptr) {
        impl_->ragdolls[slot]->RemoveFromPhysicsSystem();
        impl_->ragdolls[slot] = nullptr;
    }
}

bool PhysicsWorld::ragdoll_active(std::size_t slot) const {
    return slot < kMaxRagdolls && impl_->ragdolls[slot] != nullptr &&
           impl_->ragdolls[slot]->IsActive();
}

RagdollPose PhysicsWorld::ragdoll_pose(std::size_t slot) const {
    RagdollPose result{};
    if (slot >= kMaxRagdolls || impl_->ragdolls[slot] == nullptr) {
        return result;
    }
    JPH::RVec3 root;
    std::array<JPH::Mat44, kRagdollBoneCount> relative;
    impl_->ragdolls[slot]->GetPose(root, relative.data());
    for (std::size_t i = 0; i < result.size(); ++i) {
        const auto& matrix = relative[i];
        result[i] =
            glm::mat4{glm::vec4(from_jolt(matrix.GetAxisX()), 0.0f),
                      glm::vec4(from_jolt(matrix.GetAxisY()), 0.0f),
                      glm::vec4(from_jolt(matrix.GetAxisZ()), 0.0f),
                      glm::vec4(from_jolt(JPH::Vec3(root) + matrix.GetTranslation()), 1.0f)};
    }
    return result;
}

}  // namespace eng
