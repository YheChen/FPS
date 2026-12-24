#include "game/shared/weapon.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <span>

#include "engine/core/log.h"

namespace game {

namespace {

// Pitch and yaw deltas in milliradians. Each row is one trigger event,
// independent of pellet count, input sequence and the weapon's slot.
struct Kick {
    float pitch;
    float yaw;
};

constexpr Kick kRifle[] = {{3.0f, 0.5f}, {5.0f, -1.2f}, {6.0f, -2.0f}, {6.0f, 1.5f},
                           {5.0f, 3.0f}, {4.0f, 3.5f},  {3.0f, -1.5f}, {3.0f, -3.8f}};
constexpr Kick kSmg[] = {{1.8f, -0.7f}, {2.6f, 1.8f},  {3.0f, 2.5f},
                         {2.8f, -2.0f}, {2.5f, -3.0f}, {2.2f, 1.4f}};
constexpr Kick kShotgun[] = {{12.0f, 1.0f}, {13.0f, -2.0f}, {14.0f, 2.5f}};
constexpr Kick kSniper[] = {{1.4f, 0.0f}, {1.8f, -0.4f}, {2.0f, 0.4f}};
constexpr Kick kPistol[] = {{3.5f, 0.3f}, {4.0f, -0.5f}, {4.0f, 0.2f}};
// The LMG climbs gently and settles into a steady stream once the burst
// counter saturates at 32 (the third entry of this six-shot pattern).
constexpr Kick kLmg[] = {{1.5f, -0.6f}, {1.2f, 0.8f}, {0.0f, 0.0f},
                         {0.8f, -0.6f}, {0.6f, 0.7f}, {0.5f, -0.3f}};

std::span<const Kick> pattern_for(std::string_view name) {
    if (name == "rifle") {
        return kRifle;
    }
    if (name == "smg") {
        return kSmg;
    }
    if (name == "shotgun") {
        return kShotgun;
    }
    if (name == "sniper") {
        return kSniper;
    }
    if (name == "pistol") {
        return kPistol;
    }
    if (name == "lmg") {
        return kLmg;
    }
    return {};
}

void advance_recoil(RecoilState& recoil, const WeaponConfig& config, bool fired, float ads_fraction,
                    bool crouching, float dt) {
    if (fired) {
        const auto pattern = pattern_for(config.name);
        if (config.melee || pattern.empty()) {
            return;
        }
        const Kick kick = pattern[recoil.shots % pattern.size()];
        const float scale = 0.001f * ads_lerp(0.55f, ads_fraction) * (crouching ? 0.75f : 1.0f) *
                            config.recoil_scale;
        recoil.pitch = std::clamp(recoil.pitch + kick.pitch * scale, -0.18f, 0.18f);
        recoil.yaw = std::clamp(recoil.yaw + kick.yaw * scale, -0.08f, 0.08f);
        recoil.shots = static_cast<std::uint8_t>(std::min(32, recoil.shots + 1));
        recoil.idle = 0.0f;
        return;
    }
    if (recoil.shots == 0) {
        return;
    }
    // Do not unwind in the gap between two automatic shots. A slow weapon
    // settles before the next shot, but remembers its pattern through the
    // cooldown so a quick follow-up advances to the next row.
    recoil.idle += dt;
    if (recoil.idle > 0.13f) {
        const float step = 0.32f * dt;
        recoil.pitch -= std::clamp(recoil.pitch, -step, step);
        recoil.yaw -= std::clamp(recoil.yaw, -step, step);
    }
    const float reset_after = std::clamp(config.shot_interval_seconds() + 0.25f, 0.7f, 60.0f);
    if (recoil.idle >= reset_after) {
        recoil = {};
    }
}

std::string_view trim(std::string_view s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t' || s.front() == '\r')) {
        s.remove_prefix(1);
    }
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r')) {
        s.remove_suffix(1);
    }
    return s;
}

bool parse_float(std::string_view value, float& out) {
    const auto [ptr, ec] = std::from_chars(value.data(), value.data() + value.size(), out);
    return ec == std::errc{} && ptr == value.data() + value.size() && std::isfinite(out);
}

bool parse_bool(std::string_view value, bool& out) {
    if (value == "true" || value == "1") {
        out = true;
    } else if (value == "false" || value == "0") {
        out = false;
    } else {
        return false;
    }
    return true;
}

bool parse_int(std::string_view value, int& out) {
    const auto [ptr, ec] = std::from_chars(value.data(), value.data() + value.size(), out);
    return ec == std::errc{} && ptr == value.data() + value.size();
}

}  // namespace

std::optional<WeaponConfig> parse_weapon_config(std::string_view text) {
    WeaponConfig config;
    std::string_view rest = text;
    int line_number = 0;
    while (!rest.empty()) {
        ++line_number;
        const std::size_t newline = rest.find('\n');
        std::string_view line = trim(rest.substr(0, newline));
        rest = (newline == std::string_view::npos) ? std::string_view{} : rest.substr(newline + 1);

        if (line.empty() || line.front() == '#') {
            continue;
        }
        const std::size_t eq = line.find('=');
        if (eq == std::string_view::npos) {
            eng::log::error("weapon config line {}: expected key=value, got '{}'", line_number,
                            line);
            return std::nullopt;
        }
        const std::string_view key = trim(line.substr(0, eq));
        const std::string_view value = trim(line.substr(eq + 1));

        bool ok = true;
        if (key == "name") {
            config.name = std::string(value);
        } else if (key == "fire_sound") {
            // A bare filename, not a path: this is joined onto assets/sounds/
            // at playback, so anything with a separator or a parent-directory
            // hop would let a config reach outside the asset tree.
            ok = !value.empty() && value.find('/') == std::string_view::npos &&
                 value.find('\\') == std::string_view::npos &&
                 value.find("..") == std::string_view::npos;
            if (ok) {
                config.fire_sound = std::string(value);
            }
        } else if (key == "damage") {
            ok = parse_float(value, config.damage);
        } else if (key == "rounds_per_minute") {
            ok = parse_float(value, config.rounds_per_minute);
        } else if (key == "magazine_size") {
            ok = parse_int(value, config.magazine_size);
        } else if (key == "melee") {
            ok = parse_bool(value, config.melee);
        } else if (key == "rocket") {
            ok = parse_bool(value, config.rocket);
        } else if (key == "reload_seconds") {
            ok = parse_float(value, config.reload_seconds);
        } else if (key == "range") {
            ok = parse_float(value, config.range);
        } else if (key == "spread_degrees") {
            ok = parse_float(value, config.spread_degrees);
        } else if (key == "ads_fov_scale") {
            ok = parse_float(value, config.ads_fov_scale);
        } else if (key == "ads_spread_scale") {
            ok = parse_float(value, config.ads_spread_scale);
        } else if (key == "ads_seconds") {
            ok = parse_float(value, config.ads_seconds);
        } else if (key == "pellets") {
            ok = parse_int(value, config.pellets);
        } else if (key == "head_multiplier") {
            ok = parse_float(value, config.head_multiplier);
        } else if (key == "limb_multiplier") {
            ok = parse_float(value, config.limb_multiplier);
        } else if (key == "falloff_start_meters") {
            ok = parse_float(value, config.falloff_start_meters);
        } else if (key == "falloff_end_meters") {
            ok = parse_float(value, config.falloff_end_meters);
        } else if (key == "falloff_min_fraction") {
            ok = parse_float(value, config.falloff_min_fraction);
        } else if (key == "switch_seconds") {
            ok = parse_float(value, config.switch_seconds);
        } else if (key == "automatic") {
            ok = parse_bool(value, config.automatic);
        } else {
            eng::log::warn("weapon config line {}: unknown key '{}' (skipped)", line_number, key);
        }
        if (!ok) {
            eng::log::error("weapon config line {}: invalid value '{}' for '{}'", line_number,
                            value, key);
            return std::nullopt;
        }
    }

    if (config.rocket && (config.melee || config.pellets != 1 || config.magazine_size != 1 ||
                          config.reload_seconds <= 0.0f)) {
        eng::log::error("weapon config: a launcher needs one rocket per load and a reload time");
        return std::nullopt;
    }
    // A melee weapon legitimately has no magazine, so the usual "> 0" rule
    // would reject the one config that means it.
    if (config.magazine_size < 0 || (!config.melee && config.magazine_size <= 0)) {
        eng::log::error("weapon config: magazine_size must be > 0 unless melee=true");
        return std::nullopt;
    }
    // A falloff band that runs backwards, or a floor outside [0, 1], is a
    // typo rather than an intent -- and silently ignoring it would ship a
    // weapon doing the wrong damage at every range.
    if (config.falloff_start_meters < 0.0f || config.falloff_end_meters < 0.0f ||
        config.falloff_min_fraction < 0.0f || config.falloff_min_fraction > 1.0f ||
        (config.falloff_end_meters > 0.0f &&
         config.falloff_end_meters <= config.falloff_start_meters)) {
        eng::log::error("weapon config: falloff band must run forwards and keep a 0..1 fraction");
        return std::nullopt;
    }
    if (config.rounds_per_minute <= 0.0f || config.damage <= 0.0f || config.range <= 0.0f ||
        config.reload_seconds < 0.0f || config.pellets <= 0 || config.pellets > 32 ||
        config.spread_degrees < 0.0f || config.spread_degrees > 45.0f ||
        config.switch_seconds < 0.0f) {
        eng::log::error("weapon config: values out of range");
        return std::nullopt;
    }
    // Both scales are 1.0-relative and may only narrow. A value above 1 would
    // mean aiming makes you WORSE, which is never the intent and reads as a
    // sign typo; 0 would be an infinitely thin FOV. ads_seconds of 0 is
    // allowed and means instant sights.
    if (config.ads_fov_scale <= 0.0f || config.ads_fov_scale > 1.0f ||
        config.ads_spread_scale < 0.0f || config.ads_spread_scale > 1.0f ||
        config.ads_seconds < 0.0f) {
        eng::log::error(
            "weapon config: ads_fov_scale/ads_spread_scale must be in (0,1] and "
            "ads_seconds >= 0");
        return std::nullopt;
    }
    return config;
}

WeaponTickResult update_weapon(WeaponState& state, const WeaponConfig& config, bool fire_held,
                               bool reload_requested, float dt, bool allow_reload) {
    WeaponTickResult result;
    // Semi-automatic weapons need a fresh pull: the trigger must have been
    // released since the last shot.
    const bool trigger_pulled = fire_held && (config.automatic || !state.trigger_was_held);
    state.trigger_was_held = fire_held;

    state.cooldown_seconds = std::max(0.0f, state.cooldown_seconds - dt);

    if (state.reloading()) {
        state.reload_remaining_seconds -= dt;
        if (state.reload_remaining_seconds <= 0.0f) {
            state.reload_remaining_seconds = 0.0f;
            state.ammo = config.magazine_size;
            result.reload_finished = true;
        }
        return result;  // nothing else while reloading
    }

    // A knife has nothing to reload and never runs dry, so both the explicit
    // reload and the empty-magazine path below are skipped for it.
    if (allow_reload && !config.melee && reload_requested && state.ammo < config.magazine_size) {
        state.reload_remaining_seconds = config.reload_seconds;
        result.reload_started = true;
        return result;
    }

    if (trigger_pulled && state.cooldown_seconds <= 0.0f) {
        if (config.melee) {
            state.cooldown_seconds = config.shot_interval_seconds();
            result.fired = true;
        } else if (state.ammo > 0) {
            --state.ammo;
            state.cooldown_seconds = config.shot_interval_seconds();
            result.fired = true;
        } else {
            state.cooldown_seconds = config.shot_interval_seconds();
            result.dry_fired = true;
            if (allow_reload) {
                state.reload_remaining_seconds = config.reload_seconds;
                result.reload_started = true;
            }
        }
    }
    return result;
}

WeaponConfig effective_weapon(const Loadout& loadout, const Arsenal& arsenal, std::uint8_t slot) {
    auto gun = arsenal.at(slot);
    if (gun.melee)
        return gun;
    if (owns_weapon(loadout.upgrades, slot)) {
        gun.damage *= kZombieUpgradeDamage;
        gun.magazine_size = weapon_capacity(gun, true);
    }
    if (has_zombie_perk(loadout.zombie_perks, ZombiePerk::Ratchet))
        gun.reload_seconds *= 0.7f;
    if (has_zombie_perk(loadout.zombie_perks, ZombiePerk::Pulse))
        gun.rounds_per_minute *= 1.25f;
    return gun;
}

void reset_loadout(Loadout& loadout, const Arsenal& arsenal) {
    loadout = {.owned = loadout.owned,
               .quickdraw = loadout.quickdraw,
               .zombie_perks = loadout.zombie_perks,
               .upgrades = loadout.upgrades};
    for (std::size_t i = 0; i < kMaxWeapons; ++i) {
        if (i < arsenal.size())
            loadout.weapons[i].ammo = weapon_capacity(
                arsenal.weapons[i], owns_weapon(loadout.upgrades, static_cast<std::uint8_t>(i)));
    }
}

WeaponTickResult update_loadout(Loadout& loadout, const Arsenal& arsenal, std::uint8_t desired_slot,
                                bool fire_held, bool reload_requested, float dt,
                                bool secondary_held, bool crouching) {
    WeaponTickResult result;
    if (arsenal.empty()) {
        return result;
    }

    // A switch request is just "the newest slot the client asked for", so a
    // dropped input packet cannot lose a weapon change. A command still in
    // flight at respawn may request a weapon the new class no longer owns.
    if (desired_slot != loadout.slot && desired_slot < arsenal.size() &&
        owns_weapon(loadout.owned, desired_slot)) {
        loadout.slot = desired_slot;
        loadout.switch_remaining_seconds =
            draw_seconds(arsenal.at(desired_slot).switch_seconds, loadout.quickdraw);
        // Switching interrupts a reload on the weapon being stowed; the new
        // weapon comes up in whatever state it was left in.
        loadout.weapons[loadout.slot].trigger_was_held = true;  // require a fresh pull
        // Sights come down instantly on a switch. Easing them out would mean
        // the new weapon's first moments are rendered through the old one's
        // zoom, and a knife would briefly be scoped.
        loadout.ads_fraction = 0.0f;
        loadout.recoil = {};
        result.switched = true;
    }

    if (!owns_weapon(loadout.owned, loadout.slot) || loadout.slot >= arsenal.size())
        return result;
    WeaponState& state = loadout.weapons[loadout.slot];
    const auto config = effective_weapon(loadout, arsenal, loadout.slot);
    // Both buttons share the same gate. Pressing both makes one stab.
    const bool stab = config.melee && secondary_held;
    const bool trigger = fire_held || stab;

    // Sights track toward held/released every tick, including while the
    // weapon is still being raised and while reloading -- both of which are
    // states you can be aiming through, and neither of which should strand
    // the fraction part-way.
    loadout.ads_fraction =
        advance_ads(loadout.ads_fraction, config, secondary_held, dt, loadout.quickdraw);

    if (loadout.switch_remaining_seconds > 0.0f) {
        loadout.switch_remaining_seconds = std::max(0.0f, loadout.switch_remaining_seconds - dt);
        // Weapon is still coming up: no firing, no reloading, but the cooldown
        // and trigger state keep tracking so the transition is seamless.
        state.cooldown_seconds = std::max(0.0f, state.cooldown_seconds - dt);
        state.trigger_was_held = trigger;
        return result;
    }

    const WeaponTickResult shot =
        update_weapon(state, config, trigger, reload_requested, dt, !loadout.chamber);
    if (shot.fired && stab) {
        result.stab = true;
        state.cooldown_seconds = config.stab_seconds();
    }
    advance_recoil(loadout.recoil, config, shot.fired, loadout.ads_fraction, crouching, dt);
    result.fired = shot.fired;
    result.dry_fired = shot.dry_fired;
    result.reload_started = shot.reload_started;
    result.reload_finished = shot.reload_finished;
    return result;
}

glm::vec3 recoiled_direction(const Loadout& loadout, float yaw, float pitch) {
    constexpr float limit = glm::radians(89.0f);
    return view_direction(yaw + loadout.recoil.yaw,
                          std::clamp(pitch + loadout.recoil.pitch, -limit, limit));
}

glm::vec3 shot_direction(const Loadout& loadout, float yaw, float pitch) {
    // From the first tick of zoom the sniper hits the crosshair. Its kick
    // still moves the camera after the shot and settles before the next one.
    if (loadout.slot == kSniperSlot && loadout.ads_fraction > 0.0f)
        return view_direction(yaw, pitch);
    return recoiled_direction(loadout, yaw, pitch);
}

}  // namespace game
