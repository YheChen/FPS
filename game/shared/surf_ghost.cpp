#include "game/shared/surf_ghost.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <numbers>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

#include "engine/net/byte_buffer.h"
#include "game/shared/surf_run.h"

namespace game {
namespace {

constexpr std::uint32_t kMagic = 0x31474653u;  // SFG1, little endian
constexpr std::uint32_t kStride = 6;           // 10 Hz plus the exact finish
constexpr float kTurn = 2.0f * std::numbers::pi_v<float>;

// FNV-1a for local content identity and accidental corruption detection.
constexpr std::uint64_t kBasis = 14695981039346656037ull;
std::uint64_t append(std::uint64_t hash, std::uint8_t byte) {
    return (hash ^ byte) * 1099511628211ull;
}

std::uint64_t fingerprint(std::span<const std::uint8_t> bytes, std::uint64_t seed = kBasis) {
    for (auto byte : bytes)
        seed = append(seed, byte);
    return seed;
}

bool valid_key(SurfGhostKey key) {
    return key.course != 0 && key.movement == kSurfMovementVersion && key.gate_count > 0 &&
           key.gate_count <= kMaxSurfGates;
}

bool valid_pose(const SurfGhostPose& pose) {
    const auto& p = pose.position;
    constexpr float limit = 65536.0f;
    return std::abs(p.x) <= limit && std::abs(p.y) <= limit && std::abs(p.z) <= limit &&
           std::abs(pose.yaw) <= std::numbers::pi_v<float>;
}

constexpr std::size_t pose_count(std::uint32_t ticks) {
    return 1 + (ticks + kStride - 1) / kStride;
}

bool complete(const SurfGhost& ghost) {
    return valid_key(ghost.key) && ghost.elapsed_ticks > 0 &&
           ghost.elapsed_ticks <= kMaxSurfGhostTicks &&
           ghost.splits.size() == ghost.key.gate_count &&
           ghost.splits.back() == ghost.elapsed_ticks &&
           ghost.poses.size() == pose_count(ghost.elapsed_ticks);
}

bool valid_ghost(const SurfGhost& ghost) {
    if (!complete(ghost))
        return false;
    std::uint32_t last = 0;
    for (auto split : ghost.splits) {
        if (split <= last)
            return false;
        last = split;
    }
    return std::ranges::all_of(ghost.poses, valid_pose);
}

}  // namespace

SurfGhostKey surf_ghost_key(std::string_view map_path, std::span<const std::uint8_t> map_bytes,
                            std::size_t gate_count) {
    if (map_path.empty() || map_bytes.empty() || gate_count == 0 || gate_count > kMaxSurfGates)
        return {};
    auto hash = kBasis;
    for (char c : map_path)
        hash = append(hash, static_cast<std::uint8_t>(c));
    return {fingerprint(map_bytes, append(hash, 0)), kSurfMovementVersion, gate_count};
}

void record_surf_ghost(SurfGhost& attempt, SurfGhostKey key, const SurfRun& run,
                       SurfGhostPose before, SurfGhostPose after) {
    const auto tick = run.elapsed_ticks;
    if (run.assisted || tick == 0 || tick > kMaxSurfGhostTicks || !valid_key(key)) {
        attempt = {};
        return;
    }
    if (tick == 1) {
        attempt = {};
        attempt.key = key;
        before.yaw = std::remainder(before.yaw, kTurn);
        attempt.poses.push_back(before);
    } else if (key != attempt.key || tick != attempt.elapsed_ticks + 1) {
        attempt = {};
        return;
    }
    attempt.elapsed_ticks = tick;
    if (tick % kStride == 0 || run.finished) {
        after.yaw = std::remainder(after.yaw, kTurn);
        attempt.poses.push_back(after);
    }
    if (run.finished && run.next_gate == key.gate_count)
        attempt.splits.assign(run.splits.begin(),
                              run.splits.begin() + static_cast<std::ptrdiff_t>(run.next_gate));
}

bool faster_surf_ghost(const SurfGhost& attempt, const SurfGhost* best) {
    return (!best || (attempt.key == best->key && attempt.elapsed_ticks < best->elapsed_ticks)) &&
           valid_ghost(attempt);
}

std::optional<SurfGhostPose> sample_surf_ghost(const SurfGhost& ghost, float tick) {
    if (!complete(ghost) || !(tick >= 0.0f && tick <= static_cast<float>(ghost.elapsed_ticks)))
        return std::nullopt;
    if (tick == static_cast<float>(ghost.elapsed_ticks))
        return ghost.poses.back();
    const auto i = static_cast<std::uint32_t>(tick) / kStride;
    const auto start = i * kStride;
    const auto end = std::min(start + kStride, ghost.elapsed_ticks);
    const float t = (tick - static_cast<float>(start)) / static_cast<float>(end - start);
    const auto& a = ghost.poses[i];
    const auto& b = ghost.poses[i + 1];
    return SurfGhostPose{glm::mix(a.position, b.position, t),
                         a.yaw + std::remainder(b.yaw - a.yaw, kTurn) * t};
}

std::optional<std::int32_t> surf_split_delta(const SurfRun& run, const SurfGhost& best,
                                             std::size_t gate) {
    if (gate >= run.next_gate || gate >= run.splits.size() || gate >= best.splits.size())
        return std::nullopt;
    const auto delta = static_cast<std::int64_t>(run.splits[gate]) - best.splits[gate];
    if (delta > std::numeric_limits<std::int32_t>::max() ||
        delta < std::numeric_limits<std::int32_t>::min())
        return std::nullopt;
    return static_cast<std::int32_t>(delta);
}

std::vector<std::uint8_t> encode_surf_ghost(const SurfGhost& ghost) {
    if (!valid_ghost(ghost))
        return {};
    eng::ByteWriter w;
    w.u32(kMagic);
    w.u32(static_cast<std::uint32_t>(ghost.key.course));
    w.u32(static_cast<std::uint32_t>(ghost.key.course >> 32));
    w.u32(ghost.key.movement);
    w.u8(static_cast<std::uint8_t>(ghost.key.gate_count));
    w.u32(ghost.elapsed_ticks);
    for (const auto tick : ghost.splits)
        w.u32(tick);
    for (const auto& pose : ghost.poses) {
        w.f32(pose.position.x);
        w.f32(pose.position.y);
        w.f32(pose.position.z);
        w.f32(pose.yaw);
    }
    w.u32(static_cast<std::uint32_t>(fingerprint(w.data())));
    return {w.data().begin(), w.data().end()};
}

std::optional<SurfGhost> decode_surf_ghost(std::span<const std::uint8_t> bytes,
                                           SurfGhostKey expected) {
    if (!valid_key(expected) || bytes.size() > kMaxSurfGhostBytes || bytes.size() < 4)
        return std::nullopt;
    eng::ByteReader r(bytes);
    if (r.u32() != kMagic || r.u32() != static_cast<std::uint32_t>(expected.course) ||
        r.u32() != static_cast<std::uint32_t>(expected.course >> 32) ||
        r.u32() != expected.movement || r.u8() != expected.gate_count)
        return std::nullopt;

    SurfGhost ghost;
    ghost.key = expected;
    ghost.elapsed_ticks = r.u32().value_or(0);
    if (ghost.elapsed_ticks == 0 || ghost.elapsed_ticks > kMaxSurfGhostTicks)
        return std::nullopt;
    // Validate the exact payload length before allocating either vector.
    const auto count = pose_count(ghost.elapsed_ticks);
    if (r.remaining() != expected.gate_count * 4 + count * 16 + 4)
        return std::nullopt;
    ghost.splits.resize(expected.gate_count);
    for (auto& tick : ghost.splits)
        tick = r.u32().value_or(0);
    ghost.poses.resize(count);
    for (auto& pose : ghost.poses) {
        pose.position.x = r.f32().value_or(0.0f);
        pose.position.y = r.f32().value_or(0.0f);
        pose.position.z = r.f32().value_or(0.0f);
        pose.yaw = r.f32().value_or(0.0f);
    }
    const auto checksum = static_cast<std::uint32_t>(fingerprint(bytes.first(bytes.size() - 4)));
    if (r.u32() != checksum || !r.finished() || !valid_ghost(ghost))
        return std::nullopt;
    return ghost;
}

}  // namespace game
