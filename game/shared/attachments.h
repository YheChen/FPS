#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

#include "game/shared/weapon.h"

namespace game {

// Stable wire values. A single namespace for all sockets lets a decoder
// distinguish an unsupported part from a valid part in the wrong socket.
enum class Attachment : std::uint8_t {
    None,
    RedDot,
    Scope2x,
    Scope4x,
    Suppressor,
    Compensator,
    Foregrip,
    Extended
};

struct Attachments {
    Attachment optic = Attachment::None;
    Attachment muzzle = Attachment::None;
    Attachment grip = Attachment::None;
    Attachment magazine = Attachment::None;
    bool operator==(const Attachments&) const = default;
};

inline constexpr float kSuppressedRange = 25.0f;

enum class Socket : std::uint8_t { Any, Optic, Muzzle, Grip, Magazine };
struct AttachmentSpec {
    Attachment id;
    Socket socket;
    std::uint8_t weapons;
    std::string_view name;
    std::string_view effect;
    float aim = 1.0f;
    float fov = 0.0f;  // Zero keeps the weapon's original zoom.
    float recoil = 1.0f;
    float hip = 1.0f;
    float range = 1.0f;
    float reload = 1.0f;
    bool extended = false;
};

namespace attachment_data {
constexpr std::uint8_t mask(std::uint8_t slot) {
    return static_cast<std::uint8_t>(1u << slot);
}
inline constexpr std::uint8_t automatic = mask(kRifleSlot) | mask(kSmgSlot) | mask(kLmgSlot);
inline constexpr std::uint8_t primary = automatic | mask(kShotgunSlot) | mask(kSniperSlot);
inline constexpr std::uint8_t guns = primary | mask(kPistolSlot);
inline constexpr std::uint8_t irons = automatic | mask(kShotgunSlot) | mask(kPistolSlot);
inline constexpr std::array specs{
    AttachmentSpec{Attachment::None, Socket::Any, 0xff, "Stock", "Standard stats"},
    AttachmentSpec{Attachment::RedDot, Socket::Optic, irons, "Red dot", "Aim time -15% / FOV 95%",
                   0.85f, 0.95f},
    AttachmentSpec{Attachment::Scope2x, Socket::Optic, automatic, "2x scope",
                   "Aim time +20% / FOV 50%", 1.2f, 0.5f},
    AttachmentSpec{Attachment::Scope4x, Socket::Optic, mask(kRifleSlot) | mask(kLmgSlot),
                   "4x scope", "Aim time +40% / FOV 25%", 1.4f, 0.25f},
    AttachmentSpec{Attachment::Suppressor, Socket::Muzzle,
                   mask(kRifleSlot) | mask(kSmgSlot) | mask(kSniperSlot) | mask(kPistolSlot),
                   "Suppressor", "Heard to 25 m / range -20%", 1, 0, 1, 1, 0.8f},
    AttachmentSpec{Attachment::Compensator, Socket::Muzzle, irons, "Compensator",
                   "Recoil -25% / hip spread +20%", 1, 0, 0.75f, 1.2f},
    AttachmentSpec{Attachment::Foregrip, Socket::Grip, primary, "Foregrip",
                   "Recoil -15% / aim time +10%", 1.1f, 0, 0.85f},
    AttachmentSpec{Attachment::Extended, Socket::Magazine, guns, "Extended",
                   "Rounds +50% / reload time +25%", 1, 0, 1, 1, 1, 1.25f, true}};
}  // namespace attachment_data

inline constexpr auto kAttachmentChoices = [] {
    std::array<Attachment, attachment_data::specs.size()> choices{};
    for (std::size_t i = 0; i < choices.size(); ++i)
        choices[i] = attachment_data::specs[i].id;
    return choices;
}();

// Malformed IDs always select a descriptor with an empty weapon mask.
// This keeps display and stat queries safe even before class validation.
inline constexpr AttachmentSpec kInvalidAttachment{Attachment::None, Socket::Any, 0, "Invalid", ""};
constexpr const AttachmentSpec& attachment_spec(Attachment id) {
    const auto index = static_cast<std::size_t>(id);
    return index < attachment_data::specs.size() ? attachment_data::specs[index]
                                                 : kInvalidAttachment;
}

constexpr std::string_view attachment_name(Attachment id) {
    return attachment_spec(id).name;
}
constexpr std::string_view attachment_effect(Attachment id) {
    return attachment_spec(id).effect;
}
constexpr bool attachment_allowed(std::uint8_t slot, Attachment id) {
    return owns_weapon(attachment_spec(id).weapons, slot);
}
constexpr bool valid_attachments(std::uint8_t slot, Attachments parts) {
    const auto fits = [slot](Attachment part, Socket socket) {
        return attachment_allowed(slot, part) &&
               (part == Attachment::None || attachment_spec(part).socket == socket);
    };
    return fits(parts.optic, Socket::Optic) && fits(parts.muzzle, Socket::Muzzle) &&
           fits(parts.grip, Socket::Grip) && fits(parts.magazine, Socket::Magazine);
}

// Apply once to the base weapon. Reconciliation and respawn start from
// the original match arsenal so modifiers never compound between lives.
inline WeaponConfig fitted_weapon(const WeaponConfig& base, std::uint8_t slot, Attachments parts) {
    WeaponConfig gun = base;
    if (!valid_attachments(slot, parts) || base.melee || base.rocket)
        return gun;
    for (const auto id : {parts.optic, parts.muzzle, parts.grip, parts.magazine}) {
        if (id == Attachment::None)
            continue;
        const auto& mod = attachment_spec(id);
        gun.ads_seconds *= mod.aim;
        if (mod.fov > 0.0f)
            gun.ads_fov_scale = mod.fov;
        gun.recoil_scale *= mod.recoil;
        gun.spread_degrees *= mod.hip;
        gun.ads_spread_scale /= mod.hip;
        gun.range *= mod.range;
        gun.falloff_start_meters *= mod.range;
        gun.falloff_end_meters *= mod.range;
        gun.reload_seconds *= mod.reload;
        if (mod.extended)
            gun.magazine_size = weapon_capacity(base, true);
        if (id == Attachment::Suppressor)
            gun.suppressed = true;
    }
    return gun;
}

}  // namespace game
