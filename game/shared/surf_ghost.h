#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

#include <glm/glm.hpp>

namespace game {

struct SurfRun;

// Bump when Surf physics or timer rules change. The save format has
// its own version, independent of the network and match replays.
inline constexpr std::uint32_t kSurfMovementVersion = 1;
inline constexpr std::size_t kMaxSurfGhostBytes = 128 * 1024;
inline constexpr std::uint32_t kMaxSurfGhostTicks = 10 * 60 * 60;

struct SurfGhostKey {
    std::uint64_t course = 0;
    std::uint32_t movement = kSurfMovementVersion;
    std::size_t gate_count = 0;

    bool operator==(const SurfGhostKey&) const = default;
};

SurfGhostKey surf_ghost_key(std::string_view map_path, std::span<const std::uint8_t> map_bytes,
                            std::size_t gate_count);

// Cosmetic samples only. There is no controller, collision or input stream.
struct SurfGhostPose {
    glm::vec3 position{0.0f};
    float yaw = 0.0f;
};

struct SurfGhost {
    SurfGhostKey key;
    std::uint32_t elapsed_ticks = 0;
    std::vector<std::uint32_t> splits;
    std::vector<SurfGhostPose> poses;
};

// Record after the clock advances. Only an uninterrupted, unassisted
// finish gets splits and can replace the existing best.
void record_surf_ghost(SurfGhost& attempt, SurfGhostKey key, const SurfRun& run,
                       SurfGhostPose before, SurfGhostPose after);
bool faster_surf_ghost(const SurfGhost& attempt, const SurfGhost* best);

// Fractional simulation ticks for rendering. Negative deltas mean ahead.
std::optional<SurfGhostPose> sample_surf_ghost(const SurfGhost& ghost, float tick);
std::optional<std::int32_t> surf_split_delta(const SurfRun& run, const SurfGhost& best,
                                             std::size_t gate);

std::vector<std::uint8_t> encode_surf_ghost(const SurfGhost& ghost);
std::optional<SurfGhost> decode_surf_ghost(std::span<const std::uint8_t> bytes,
                                           SurfGhostKey expected);

}  // namespace game
