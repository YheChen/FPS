#include "game/shared/replay.h"
#include "game/shared/breakables.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <ios>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

#include "engine/assets/paths.h"
#include "engine/net/byte_buffer.h"
#include "game/shared/traversal.h"
#include "game/shared/zombies.h"

namespace game {
namespace {

constexpr std::uint8_t kMagic[] = {'F', 'P', 'S', 'R'};
constexpr std::size_t kMaxMapPath = 128;
constexpr std::size_t kMaxWeaponText = 64;
constexpr std::size_t kMaxMessage = 64;  // A full hello fits in 60 bytes.
constexpr std::uint8_t kBotEvent = 3;    // Follows the three NetEvent types.

bool plain_text(std::string_view text, std::size_t limit) {
    return !text.empty() && text.size() <= limit && std::ranges::none_of(text, [](char c) {
        return static_cast<unsigned char>(c) < 32 || c == 127;
    });
}

bool safe_asset(std::string_view path, std::size_t limit) {
    return plain_text(path, limit) && !path.contains(':') &&
           eng::normalize_asset_path(path) == path && !eng::asset_path_escapes_root(path);
}

// A single field order for both directions. Keep the actual floating-point
// values, including custom tuning and the Deadly preset's 1e9-second burst.
constexpr std::array kBotFields{&BotConfig::turn_speed,
                                &BotConfig::sight_range,
                                &BotConfig::fire_cone_radians,
                                &BotConfig::preferred_range,
                                &BotConfig::engage_range,
                                &BotConfig::strafe_seconds,
                                &BotConfig::wander_seconds,
                                &BotConfig::jump_chance,
                                &BotConfig::wall_avoid_distance,
                                &BotConfig::grenade_chance_per_second,
                                &BotConfig::grenade_min_range,
                                &BotConfig::grenade_cook_chance,
                                &BotConfig::grenade_cook_max_seconds,
                                &BotConfig::reaction_seconds,
                                &BotConfig::aim_error_radians,
                                &BotConfig::aim_drift_hz,
                                &BotConfig::burst_seconds,
                                &BotConfig::burst_pause_seconds,
                                &BotConfig::route_repath_seconds,
                                &BotConfig::route_waypoint_radius,
                                &BotConfig::route_stuck_seconds,
                                &BotConfig::route_stuck_distance,
                                &BotConfig::route_roam_min_distance};

constexpr std::array kWeaponFields{&WeaponConfig::damage,
                                   &WeaponConfig::rounds_per_minute,
                                   &WeaponConfig::reload_seconds,
                                   &WeaponConfig::range,
                                   &WeaponConfig::spread_degrees,
                                   &WeaponConfig::head_multiplier,
                                   &WeaponConfig::limb_multiplier,
                                   &WeaponConfig::falloff_start_meters,
                                   &WeaponConfig::falloff_end_meters,
                                   &WeaponConfig::falloff_min_fraction,
                                   &WeaponConfig::ads_fov_scale,
                                   &WeaponConfig::ads_spread_scale,
                                   &WeaponConfig::ads_seconds,
                                   &WeaponConfig::switch_seconds};

bool valid_bots(const BotConfig& config) {
    for (auto field : kBotFields) {
        const float maximum = field == &BotConfig::burst_seconds ? 1e9f : 10000.0f;
        if (!(config.*field >= 0.0f && config.*field <= maximum))
            return false;
    }
    return (!config.weapon_slot || *config.weapon_slot < kMaxWeapons) &&
           config.jump_chance <= 1.0f && config.grenade_cook_chance <= 1.0f;
}

bool valid_weapon(const WeaponConfig& gun) {
    // Replay headers carry the match arsenal. The roster and class inputs
    // recreate the per-player modifiers exactly once.
    if (gun.recoil_scale != 1.0f || gun.suppressed)
        return false;
    if (!plain_text(gun.name, kMaxWeaponText) || !safe_asset(gun.fire_sound, kMaxWeaponText) ||
        gun.fire_sound.contains('/'))
        return false;
    for (auto field : kWeaponFields) {
        if (!(gun.*field >= 0.0f && gun.*field <= 10000.0f))
            return false;
    }
    return gun.rounds_per_minute >= 1.0f && gun.range > 0.0f && gun.spread_degrees <= 45.0f &&
           gun.head_multiplier <= 100.0f && gun.limb_multiplier <= 100.0f &&
           gun.magazine_size >= (gun.melee ? 0 : 1) && gun.magazine_size <= 65535 &&
           gun.pellets > 0 && gun.pellets <= 32 &&
           (gun.falloff_end_meters == 0.0f || gun.falloff_end_meters > gun.falloff_start_meters) &&
           gun.falloff_min_fraction <= 1.0f && gun.ads_spread_scale <= 1.0f &&
           gun.ads_fov_scale > 0.0f && gun.ads_fov_scale <= 1.0f &&
           (!gun.rocket || (!gun.melee && gun.pellets == 1 && gun.magazine_size == 1 &&
                            gun.reload_seconds > 0.0f));
}

void write_weapon(eng::ByteWriter& w, const WeaponConfig& gun) {
    w.str(gun.name);
    w.str(gun.fire_sound);
    w.u16(static_cast<std::uint16_t>(gun.magazine_size));
    w.u8(static_cast<std::uint8_t>(gun.pellets));
    w.u8(gun.automatic);
    w.u8(gun.melee);
    w.u8(gun.rocket);
    for (auto field : kWeaponFields)
        w.f32(gun.*field);
}

bool read_weapon(eng::ByteReader& r, WeaponConfig& gun) {
    auto name = r.str(kMaxWeaponText);
    auto sound = r.str(kMaxWeaponText);
    const auto magazine = r.u16();
    const auto pellets = r.u8();
    const auto automatic = r.u8();
    const auto melee = r.u8();
    const auto rocket = r.u8();
    if (!name || !sound || !magazine || !pellets || !automatic || *automatic > 1 || !melee ||
        *melee > 1 || !rocket || *rocket > 1)
        return false;
    gun.name = std::move(*name);
    gun.fire_sound = std::move(*sound);
    gun.magazine_size = *magazine;
    gun.pellets = *pellets;
    gun.automatic = *automatic != 0;
    gun.melee = *melee != 0;
    gun.rocket = *rocket != 0;
    for (auto field : kWeaponFields)
        gun.*field = r.f32().value_or(0.0f);
    return r.ok() && valid_weapon(gun);
}

bool valid_players(std::span<const ReplayPlayer> players, MatchMode mode) {
    if (mode == MatchMode::Zombies &&
        (players.size() > kMaxZombiePlayers ||
         std::ranges::count_if(players, [](const auto& p) { return p.bot; }) > kMaxZombieBots ||
         std::ranges::any_of(players, [](const auto& p) { return p.team != Team::A; })))
        return false;
    std::array<bool, kMaxPlayers> seen{};
    for (std::size_t i = 0; i < players.size(); ++i) {
        const auto& p = players[i];
        if (p.id >= kMaxPlayers || seen[p.id] || !plain_text(p.name, kMaxNameLength) ||
            p.team > Team::B || !valid_class(p.selected) ||
            (!p.alias.empty() && !valid_profile_secret(p.alias)) ||
            (p.bot && (!p.alias.empty() || p.peer != 0)))
            return false;
        seen[p.id] = true;
        for (float axis : {p.spawn.x, p.spawn.y, p.spawn.z}) {
            if (!std::isfinite(axis) || std::abs(axis) > 10000.0f)
                return false;
        }
        for (const auto& prev : players.first(i)) {
            if ((!p.bot && !prev.bot && p.peer == prev.peer) ||
                (!p.alias.empty() && p.alias == prev.alias))
                return false;
        }
    }
    return true;
}

void write_player(eng::ByteWriter& w, const ReplayPlayer& p) {
    w.u8(p.id);
    w.str(p.name);
    w.f32(p.spawn.x);
    w.f32(p.spawn.y);
    w.f32(p.spawn.z);
    w.u8(p.bot);
    w.u32(p.peer);
    w.u8(static_cast<std::uint8_t>(p.team));
    write_class(w, p.selected);
    w.u32(p.sequence);
    w.u8(!p.alias.empty());
    if (!p.alias.empty())
        w.str(p.alias);
}

bool read_player(eng::ByteReader& r, ReplayPlayer& p) {
    p.id = r.u8().value_or(kNoPlayer);
    p.name = r.str(kMaxNameLength).value_or("");
    p.spawn.x = r.f32().value_or(0.0f);
    p.spawn.y = r.f32().value_or(0.0f);
    p.spawn.z = r.f32().value_or(0.0f);
    const auto bot = r.u8();
    p.peer = r.u32().value_or(0);
    p.team = static_cast<Team>(r.u8().value_or(0));
    const auto selected = read_class(r);
    if (!selected)
        return false;
    p.selected = *selected;
    p.sequence = r.u32().value_or(0);
    const auto alias = r.u8();
    if (!bot || *bot > 1 || !alias || *alias > 1)
        return false;
    p.bot = *bot != 0;
    if (*alias)
        p.alias = r.str(kProfileSecretLength).value_or("");
    return r.ok();
}

bool valid_event(const ReplayEvent& entry) {
    const auto& event = entry.event;
    if (entry.team_a && event.type != eng::NetEvent::Type::Disconnected &&
        (event.type != eng::NetEvent::Type::Message || event.data.empty() ||
         event.data.front() != static_cast<std::uint8_t>(MessageType::ClientHello)))
        return false;
    if (entry.control != ReplayControl::None) {
        if (!entry.add_bot.empty() || !event.data.empty() || entry.team_a)
            return false;
        if (entry.control == ReplayControl::OpenDoor || entry.control == ReplayControl::CloseDoor)
            return event.peer < kMaxDoors;
        if (entry.control == ReplayControl::BreakCover)
            return event.peer > 0 && event.peer <= kMaxBreakables;
        return entry.control >= ReplayControl::PauseA &&
               entry.control <= ReplayControl::RestoreCover && !event.peer;
    }
    if (!entry.add_bot.empty())
        return plain_text(entry.add_bot, kMaxNameLength) && event.data.empty() &&
               (entry.add_bot == "-" ? event.peer < kMaxPlayers : event.peer == 0);
    if (event.type > eng::NetEvent::Type::Message || event.channel > eng::NetChannel::Sequenced)
        return false;
    return event.type == eng::NetEvent::Type::Message ? valid_replay_message(event.data)
                                                      : event.data.empty();
}

void write_event(eng::ByteWriter& w, const ReplayEvent& entry) {
    w.u32(entry.tick);
    w.u32(entry.event.peer);
    if (entry.control != ReplayControl::None) {
        w.u8(static_cast<std::uint8_t>(entry.control));
        w.u16(0);
        return;
    }
    if (!entry.add_bot.empty()) {
        w.u8(kBotEvent);
        w.str(entry.add_bot);
        return;
    }
    w.u8(static_cast<std::uint8_t>(entry.event.type));
    w.u8(static_cast<std::uint8_t>(static_cast<unsigned>(entry.event.channel) |
                                   (entry.team_a ? 0x80u : 0u)));
    if (entry.team_a)
        w.u16(*entry.team_a);
    w.u8(static_cast<std::uint8_t>(entry.event.data.size()));
    for (auto byte : entry.event.data)
        w.u8(byte);
}

bool read_event(eng::ByteReader& r, ReplayEvent& entry) {
    entry.tick = r.u32().value_or(0);
    entry.event.peer = r.u32().value_or(0);
    const auto type = r.u8();
    if (!type)
        return false;
    if (*type >= static_cast<std::uint8_t>(ReplayControl::PauseA)) {
        entry.control = static_cast<ReplayControl>(*type);
        if (r.u16() != 0)
            return false;
    } else if (*type == kBotEvent) {
        entry.add_bot = r.str(kMaxNameLength).value_or("");
    } else {
        entry.event.type = static_cast<eng::NetEvent::Type>(*type);
        const auto flags = r.u8().value_or(0);
        entry.event.channel = static_cast<eng::NetChannel>(flags & 0x7fu);
        if (flags & 0x80u)
            entry.team_a = r.u16();
        const auto size = r.u8();
        if (!size || *size > kMaxMessage || *size > r.remaining())
            return false;
        entry.event.data.resize(*size);
        for (auto& byte : entry.event.data)
            byte = r.u8().value_or(0);
    }
    return r.ok() && valid_event(entry);
}

bool valid_controls(const Replay& replay) {
    if (replay.overtime && replay.mode != MatchMode::Search)
        return false;
    std::optional<std::uint32_t> start;
    for (const auto& event : replay.events) {
        if (party_mode(replay.mode) && event.team_a)
            return false;  // Skill balancing cannot override a party match's teams.
        if (start && event.tick - *start >= kPauseTicks)
            start.reset();
        if (event.control == ReplayControl::Resume) {
            if (!start)
                return false;
            start.reset();
        } else if (event.control == ReplayControl::PauseA ||
                   event.control == ReplayControl::PauseB) {
            if (start || party_mode(replay.mode))
                return false;
            start = event.tick;
        }
    }
    return true;
}

bool valid_mark(const ReplayMark& mark) {
    return mark.player < kMaxPlayers || (!mark.kill && mark.player == kNoPlayer);
}

bool valid_header(const Replay& replay, std::size_t weapons) {
    return valid_replay_map(replay.map_path) && replay.mode <= kLastMatchMode && weapons > 0 &&
           weapons <= kMaxWeapons && (replay.rules.weapons & ((1u << weapons) - 1u)) != 0 &&
           (weapons == kMaxWeapons ||
            (replay.mode != MatchMode::GunGame && replay.mode != MatchMode::Duel &&
             !party_mode(replay.mode))) &&
           replay.end_tick >= replay.start_tick &&
           replay.end_tick - replay.start_tick <= kMaxReplayTicks &&
           std::in_range<std::uint32_t>(replay.next_spawn) && replay.zombie_round >= 1 &&
           replay.zombie_round <= kMaxZombieRound && replay.zombie_crowd <= kMaxZombieCrowd &&
           (replay.mode == MatchMode::Zombies ||
            (replay.zombie_round == 1 && replay.zombie_crowd == 0));
}

}  // namespace

bool valid_replay_map(std::string_view path) {
    return safe_asset(path, kMaxMapPath);
}

bool valid_replay_message(std::span<const std::uint8_t> data) {
    if (data.size() > kMaxMessage)
        return false;
    eng::ByteReader r{data};
    const auto type = read_message_type(r);
    if (!type)
        return false;
    switch (*type) {
        case MessageType::ClientHello: {
            const auto hello = read_client_hello(r);
            return hello && !hello->spectator && plain_text(hello->name, kMaxNameLength);
        }
        case MessageType::Input:
            return read_input_packet(r).has_value();
        case MessageType::ClassChoice:
            return read_class_choice(r).has_value();
        case MessageType::PingRequest:
            return read_ping_request(r).has_value();
        case MessageType::VoteCast:
            return read_vote_cast(r).has_value();
        default:
            return false;
    }
}

std::vector<std::uint8_t> encode_replay(const Replay& replay) {
    if (!valid_header(replay, replay.arsenal.size()) || !valid_bots(replay.bots) ||
        !valid_rules(replay.rules, replay.mode) || replay.players.size() > kMaxPlayers ||
        !valid_players(replay.players, replay.mode) || replay.events.size() > kMaxReplayEvents ||
        replay.marks.size() > kMaxReplayMarks || !valid_controls(replay))
        return {};
    eng::ByteWriter w;
    for (auto byte : kMagic)
        w.u8(byte);
    w.u16(kReplayVersion);
    w.u16(kProtocolVersion);
    w.str(replay.map_path);
    w.u8(static_cast<std::uint8_t>(replay.mode));
    w.u8(replay.warmup);
    w.u8(static_cast<std::uint8_t>((replay.restarted ? 1 : 0) | (replay.overtime ? 4 : 0)));
    w.u32(replay.start_tick);
    w.u32(replay.end_tick);
    w.u32(static_cast<std::uint32_t>(replay.next_spawn));
    w.u32(replay.checksum);
    w.u16(replay.zombie_round);
    w.u8(replay.zombie_crowd);
    w.u32(replay.open_doors);
    w.u8(static_cast<std::uint8_t>(replay.arsenal.size()));
    for (const auto& gun : replay.arsenal.weapons) {
        if (!valid_weapon(gun))
            return {};
        write_weapon(w, gun);
    }
    for (auto field : kBotFields)
        w.f32(replay.bots.*field);
    w.u8(replay.bots.weapon_slot.value_or(kNoPlayer));
    write_house_rules(w, replay.rules);
    w.u8(static_cast<std::uint8_t>(replay.players.size()));
    for (const auto& player : replay.players)
        write_player(w, player);

    w.u32(static_cast<std::uint32_t>(replay.marks.size()));
    auto previous = replay.start_tick;
    for (const auto& mark : replay.marks) {
        if (mark.tick < previous || mark.tick > replay.end_tick || !valid_mark(mark))
            return {};
        w.u32(mark.tick);
        w.u8(mark.kill);
        w.u8(mark.player);
        previous = mark.tick;
    }
    w.u32(static_cast<std::uint32_t>(replay.events.size()));
    previous = replay.start_tick;
    for (const auto& entry : replay.events) {
        if (entry.tick < previous || entry.tick > replay.end_tick || !valid_event(entry) ||
            w.size() + (entry.team_a ? 13u : 11u) + entry.event.data.size() + entry.add_bot.size() >
                kMaxReplayBytes)
            return {};
        write_event(w, entry);
        previous = entry.tick;
    }
    return {w.data().begin(), w.data().end()};
}

std::optional<Replay> decode_replay(std::span<const std::uint8_t> bytes) {
    if (bytes.size() > kMaxReplayBytes)
        return std::nullopt;
    eng::ByteReader r{bytes};
    for (auto byte : kMagic) {
        if (r.u8() != byte)
            return std::nullopt;
    }
    if (r.u16() != kReplayVersion || r.u16() != kProtocolVersion)
        return std::nullopt;
    Replay replay;
    replay.map_path = r.str(kMaxMapPath).value_or("");
    replay.mode = static_cast<MatchMode>(r.u8().value_or(0));
    const auto warmup = r.u8();
    const auto restarted = r.u8();
    replay.start_tick = r.u32().value_or(0);
    replay.end_tick = r.u32().value_or(0);
    replay.next_spawn = r.u32().value_or(0);
    replay.checksum = r.u32().value_or(0);
    replay.zombie_round = r.u16().value_or(0);
    replay.zombie_crowd = r.u8().value_or(0xff);
    const auto open_doors = r.u32();
    if (!open_doors)
        return std::nullopt;
    replay.open_doors = *open_doors;
    const auto weapons = r.u8();
    if (!warmup || *warmup > 1 || !restarted || (*restarted & ~5) || !weapons ||
        !valid_header(replay, *weapons))
        return std::nullopt;
    replay.warmup = *warmup != 0;
    replay.restarted = (*restarted & 1) != 0;
    replay.overtime = (*restarted & 4) != 0;
    replay.arsenal.weapons.resize(*weapons);
    for (auto& gun : replay.arsenal.weapons) {
        if (!read_weapon(r, gun))
            return std::nullopt;
    }
    for (auto field : kBotFields)
        replay.bots.*field = r.f32().value_or(0.0f);
    const auto slot = r.u8();
    if (!slot)
        return std::nullopt;
    if (*slot != kNoPlayer)
        replay.bots.weapon_slot = *slot;
    const auto rules = read_house_rules(r, replay.mode);
    if (!rules)
        return std::nullopt;
    replay.rules = *rules;
    if (!valid_header(replay, *weapons))
        return std::nullopt;
    const auto players = r.u8();
    if (!valid_bots(replay.bots) || !players || *players > kMaxPlayers)
        return std::nullopt;
    replay.players.resize(*players);
    for (auto& player : replay.players) {
        if (!read_player(r, player))
            return std::nullopt;
    }
    if (!valid_players(replay.players, replay.mode))
        return std::nullopt;

    const auto marks = r.u32();
    if (!marks || *marks > kMaxReplayMarks || *marks > r.remaining() / 6)
        return std::nullopt;
    replay.marks.reserve(*marks);
    auto previous = replay.start_tick;
    for (std::uint32_t i = 0; i < *marks; ++i) {
        const auto tick = r.u32();
        const auto kill = r.u8();
        const auto player = r.u8();
        if (!tick || *tick < previous || *tick > replay.end_tick || !kill || *kill > 1 || !player)
            return std::nullopt;
        replay.marks.push_back({*tick, *kill != 0, *player});
        if (!valid_mark(replay.marks.back()))
            return std::nullopt;
        previous = *tick;
    }
    const auto events = r.u32();
    if (!events || *events > kMaxReplayEvents || *events > r.remaining() / 11)
        return std::nullopt;
    replay.events.reserve(*events);
    previous = replay.start_tick;
    for (std::uint32_t i = 0; i < *events; ++i) {
        auto& entry = replay.events.emplace_back();
        if (!read_event(r, entry) || entry.tick < previous || entry.tick > replay.end_tick)
            return std::nullopt;
        previous = entry.tick;
    }
    if (!r.finished() || !valid_controls(replay))
        return std::nullopt;
    return replay;
}

bool write_replay_file(const std::filesystem::path& path, const Replay& replay) {
    const auto bytes = encode_replay(replay);
    if (bytes.empty())
        return false;
    std::error_code error;
    if (path.has_parent_path())
        std::filesystem::create_directories(path.parent_path(), error);
    if (error)
        return false;
    std::ofstream stream(path, std::ios::binary);
    stream.write(reinterpret_cast<const char*>(bytes.data()),
                 static_cast<std::streamsize>(bytes.size()));
    stream.close();
    return stream.good();
}

std::optional<Replay> read_replay_file(const std::filesystem::path& path) {
    std::ifstream stream(path, std::ios::binary | std::ios::ate);
    const std::streamoff size = stream.tellg();
    if (size <= 0 || size > static_cast<std::streamoff>(kMaxReplayBytes))
        return std::nullopt;
    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(size));
    stream.seekg(0);
    if (!stream.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(size)) ||
        stream.peek() != std::ifstream::traits_type::eof())
        return std::nullopt;
    return decode_replay(bytes);
}

}  // namespace game
