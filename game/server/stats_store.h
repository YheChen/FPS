#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "game/server/moderation.h"
#include "game/shared/challenges.h"
#include "game/shared/cosmetics.h"
#include "game/shared/rating.h"

// Career statistics that survive a restart.
//
// Profiles are keyed by a SHA-1 digest computed at hello. A name is just
// the latest display name. Pre-profile rows have no way to prove ownership
// and stay on the leaderboard separately, even when the names match.
//
// The file is a small self-describing binary blob written through the same
// ByteWriter/ByteReader used for the network protocol, so a corrupt or
// truncated file is rejected by the same discipline as a hostile packet.
// Writes go to a temporary file and are renamed over the target, which is
// atomic on POSIX and on Windows -- a crash mid-save leaves the previous file
// intact rather than a half-written one.
namespace game {

struct PlayerRecord {
    std::string name;
    std::uint32_t kills = 0;
    std::uint32_t deaths = 0;
    std::uint32_t matches = 0;
    std::uint32_t xp = 0;
    std::string profile{};        // Server-only digest. Empty for legacy rows.
    std::uint16_t best_wave = 0;  // Highest wave reached in a finished Survival run.
    SkillRating rating{};         // Server-only. Rated matches are independent of career matches.
    ChallengeProgress challenges{};  // Private counters and achievement dates.
    std::uint16_t owned = 0;         // Server-earned cosmetic IDs, independent of weapons.
    Cosmetics equipped{};
    std::uint16_t best_round = 0;       // Highest round reached in a finished Zombies run.
    std::uint16_t earliest_escape = 0;  // Zero until the first successful landing.
};

// Bounded per table. Fresh profiles can only evict other profiles, so a full
// old leaderboard survives the upgrade and cannot prevent new players joining.
inline constexpr std::size_t kMaxStatsRecords = 500;

class StatsStore {
public:
    StatsStore() = default;

    // A missing file is a normal first run and leaves the store healthy and
    // empty. A file that exists but does not parse is NOT normal: it loads
    // nothing and leaves the store UNHEALTHY, which makes save() refuse.
    // Silently starting over would turn one bad read into permanent data
    // loss on the next write.
    static StatsStore open(std::filesystem::path path);

    // A missing or malformed digest cannot fall back to a name lookup.
    void record_kill(std::string_view name, std::string_view profile);
    void record_death(std::string_view name, std::string_view profile);
    void record_match(std::string_view name, std::string_view profile, std::uint32_t xp_award,
                      std::uint16_t wave = 0, std::uint16_t round = 0, bool escaped = false);
    void record_rating(std::string_view name, std::string_view profile, const SkillRating& rating);
    // Apply a server-counted progress change and its reward together.
    void apply_challenges(std::string_view name, std::string_view profile,
                          const ChallengeProgress& state, std::uint32_t xp_award);
    // Never create a row or accept a new ownership mask from an equip request.
    bool equip_cosmetics(std::string_view profile, Cosmetics choice);
    const PlayerRecord* find_profile(std::string_view profile) const;

    // Legacy name-keyed records only.
    void record_kill(std::string_view name);
    void record_death(std::string_view name);
    void record_match(std::string_view name);
    const PlayerRecord* find(std::string_view name) const;

    // Writes via a temporary file and an atomic rename. Returns false and
    // writes nothing if the store is unhealthy or the path is unset.
    bool save() const;

    // Apply the server's current name rules to all public results, including
    // records saved before the rules changed. Never rewrite profile history.
    void set_name_filter(const WordFilter& filter) { name_filter_ = filter; }

    // Both tables ranked by kills, then fewer deaths, name and profile.
    std::vector<PlayerRecord> top(std::size_t count) const;
    // Profiles with completed Survival runs, ordered by wave, then name and profile.
    std::vector<PlayerRecord> top_waves(std::size_t count) const;
    // Profiles with finished Zombies runs, ordered by round, then name and profile.
    std::vector<PlayerRecord> top_escapes(std::size_t count) const;
    std::vector<PlayerRecord> top_rounds(std::size_t count) const;
    // Only profiles that have completed placements. Never send their raw ratings.
    std::vector<PlayerRecord> top_ratings(std::size_t count) const;

    std::size_t size() const { return legacy_.size() + profiles_.size(); }
    bool healthy() const { return healthy_; }
    const std::filesystem::path& path() const { return path_; }

    // Serialization is exposed for tests: a round-trip through bytes is the
    // property worth checking, and it should not need a filesystem.
    std::vector<std::uint8_t> serialize() const;
    static std::optional<StatsStore> deserialize(const std::vector<std::uint8_t>& bytes);

private:
    PlayerRecord* touch(std::string_view name, std::optional<std::string_view> profile);

    // Key order makes serialization and eviction ties deterministic.
    using Records = std::map<std::string, PlayerRecord, std::less<>>;
    Records legacy_;
    Records profiles_;
    WordFilter name_filter_;
    std::filesystem::path path_;
    bool healthy_ = true;
};

}  // namespace game
