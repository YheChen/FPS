#include "game/server/stats_store.h"

#include <algorithm>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <iterator>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>

#include "engine/core/log.h"
#include "engine/net/byte_buffer.h"
#include "game/shared/challenges.h"
#include "game/shared/cosmetics.h"
#include "game/shared/protocol.h"
#include "game/shared/rating.h"

namespace game {

namespace {

// Distinct from any protocol magic: this file outlives the process that wrote
// it, so it has to say what it is rather than be identified by where it sits.
constexpr char kMagic[8] = {'F', 'P', 'S', 'S', 'T', 'A', 'T', '\0'};
constexpr std::uint16_t kStatsVersion = 9;

// Keep both doubles bit-exact across restarts. The network buffer only has
// f32, so use two little-endian words per value on disk.
void write_f64(eng::ByteWriter& writer, double value) {
    const auto bits = std::bit_cast<std::uint64_t>(value);
    writer.u32(static_cast<std::uint32_t>(bits));
    writer.u32(static_cast<std::uint32_t>(bits >> 32));
}

std::optional<double> read_f64(eng::ByteReader& reader) {
    const auto low = reader.u32();
    const auto high = reader.u32();
    if (!low || !high)
        return std::nullopt;
    return std::bit_cast<double>((static_cast<std::uint64_t>(*high) << 32) | *low);
}

constexpr std::size_t kProfileLength = 40;
bool valid_profile(std::string_view profile) {
    return profile.size() == kProfileLength &&
           profile.find_first_not_of("0123456789abcdef") == std::string_view::npos;
}

void award_xp(PlayerRecord& record, std::uint32_t amount) {
    record.xp += std::min(amount, std::numeric_limits<std::uint32_t>::max() - record.xp);
    record.owned = earned_cosmetics(record.xp);
}

std::uint64_t activity(const PlayerRecord& record) {
    // Rated losses for leaving can outnumber finished career matches.
    return static_cast<std::uint64_t>(record.kills) + record.deaths +
           std::max(record.matches, record.rating.matches);
}

}  // namespace

std::vector<std::uint8_t> StatsStore::serialize() const {
    eng::ByteWriter writer;
    for (const char c : kMagic) {
        writer.u8(static_cast<std::uint8_t>(c));
    }
    writer.u16(kStatsVersion);
    // Keep the v1 name table intact. V2 appended a separate profile table
    // with digests and XP. V3 adds best wave, v4 rating and v5 challenge
    // progress. V6 appends the earned inventory and equipment.
    // V7 appends the best Zombies round. V8 expands both achievement
    // arrays from 40 to 44 entries. v9 has 46 goals and adds a u16 earliest
    // escape after best_round. These additions affect profiles only.
    const auto write_rows = [&](const Records& rows) {
        writer.u32(static_cast<std::uint32_t>(rows.size()));
        for (const auto& [key, record] : rows) {
            writer.str(record.name);
            writer.u32(record.kills);
            writer.u32(record.deaths);
            writer.u32(record.matches);
            if (!record.profile.empty()) {
                writer.str(record.profile);
                writer.u32(record.xp);
                writer.u16(record.best_wave);
                write_f64(writer, record.rating.mean);
                write_f64(writer, record.rating.deviation);
                writer.u32(record.rating.matches);
                write_challenge_state(writer, record.challenges);
                writer.u16(record.owned);
                writer.u8(record.equipped.skin);
                writer.u8(record.equipped.emblem);
                writer.u8(record.equipped.spray);
                writer.u16(record.best_round);
                writer.u16(record.earliest_escape);
            }
        }
    };
    write_rows(legacy_);
    write_rows(profiles_);
    const std::span<const std::uint8_t> written = writer.data();
    return std::vector<std::uint8_t>{written.begin(), written.end()};
}

std::optional<StatsStore> StatsStore::deserialize(const std::vector<std::uint8_t>& bytes) {
    eng::ByteReader reader{{bytes.data(), bytes.size()}};
    for (const char expected : kMagic) {
        const auto byte = reader.u8();
        if (!byte || *byte != static_cast<std::uint8_t>(expected)) {
            return std::nullopt;
        }
    }
    const auto version = reader.u16();
    if (!version || *version < 1 || *version > kStatsVersion) {
        return std::nullopt;
    }

    const auto read_rows = [&](Records& rows, bool profiled) {
        const auto count = reader.u32();
        if (!count || *count > kMaxStatsRecords) {
            return false;
        }
        for (std::uint32_t i = 0; i < *count; ++i) {
            const auto name = reader.str(kMaxNameLength);
            const auto kills = reader.u32();
            const auto deaths = reader.u32();
            const auto matches = reader.u32();
            if (!name || !kills || !deaths || !matches) {
                return false;
            }
            PlayerRecord record{*name, *kills, *deaths, *matches};
            if (profiled) {
                const auto profile = reader.str(kProfileLength);
                const auto xp = reader.u32();
                if (!profile || !valid_profile(*profile) || !xp) {
                    return false;
                }
                record.profile = *profile;
                record.xp = *xp;
                if (*version >= 3) {
                    const auto wave = reader.u16();
                    if (!wave || *wave > kMaxSurvivalWave) {
                        return false;
                    }
                    record.best_wave = *wave;
                }
                if (*version >= 4) {
                    const auto mean = read_f64(reader);
                    const auto deviation = read_f64(reader);
                    const auto rated = reader.u32();
                    if (!mean || !deviation || !rated)
                        return false;
                    record.rating = {*mean, *deviation, *rated};
                    if (!valid_rating(record.rating))
                        return false;
                }
                if (*version >= 5) {
                    const auto state =
                        read_challenge_state(reader, *version < 8    ? 40u
                                                     : *version == 8 ? 44u
                                                                     : kAchievementCount);
                    if (!state)
                        return false;
                    record.challenges = *state;
                }
                // Old profiles get credit for all past XP. A newer file must
                // agree with the level curve and may only equip earned art.
                record.owned = earned_cosmetics(record.xp);
                if (*version >= 6) {
                    const auto owned = reader.u16();
                    const auto skin = reader.u8();
                    const auto emblem = reader.u8();
                    const auto spray = reader.u8();
                    if (!owned || *owned != record.owned || !skin || !emblem || !spray)
                        return false;
                    record.equipped = {*skin, *emblem, *spray};
                    if (!owns_cosmetics(*owned, record.equipped))
                        return false;
                }
                if (*version >= 7) {
                    const auto round = reader.u16();
                    if (!round || *round > kMaxZombieRound)
                        return false;
                    record.best_round = *round;
                }
                if (*version >= 9) {
                    const auto escape = reader.u16();
                    if (!escape ||
                        (*escape && (*escape < kZombieExfilRound || *escape > record.best_round)))
                        return false;
                    record.earliest_escape = *escape;
                }
            }
            const auto& key = profiled ? record.profile : record.name;
            if (!rows.emplace(key, record).second) {
                return false;
            }
        }
        return true;
    };

    StatsStore store;
    if (!read_rows(store.legacy_, false) || (*version >= 2 && !read_rows(store.profiles_, true)) ||
        !reader.finished()) {
        return std::nullopt;
    }
    return store;
}

StatsStore StatsStore::open(std::filesystem::path path) {
    StatsStore store;
    store.path_ = std::move(path);

    std::error_code ec;
    if (!std::filesystem::exists(store.path_, ec)) {
        eng::log::info("Stats: starting a new file at '{}'", store.path_.string());
        return store;
    }

    std::ifstream file(store.path_, std::ios::binary);
    if (!file) {
        eng::log::error("Stats: '{}' exists but could not be opened; not saving over it",
                        store.path_.string());
        store.healthy_ = false;
        return store;
    }
    const std::vector<std::uint8_t> bytes{std::istreambuf_iterator<char>(file),
                                          std::istreambuf_iterator<char>()};
    auto parsed = deserialize(bytes);
    if (!parsed) {
        // Deliberately fatal to saving rather than to starting: the server
        // keeps running and keeps playing, it just refuses to overwrite a
        // file it could not read. Losing a session of stats beats losing all
        // of them.
        eng::log::error(
            "Stats: '{}' is corrupt or from another version ({} bytes). "
            "Keeping it and NOT saving over it -- move it aside to start fresh.",
            store.path_.string(), bytes.size());
        store.healthy_ = false;
        return store;
    }

    parsed->path_ = store.path_;
    eng::log::info("Stats: loaded {} players from '{}'", parsed->size(), store.path_.string());
    return *parsed;
}

bool StatsStore::save() const {
    if (!healthy_) {
        return false;  // already logged at open()
    }
    if (path_.empty()) {
        return false;
    }

    // Same directory, so the rename below cannot cross a filesystem boundary
    // -- which is the one way an "atomic" rename silently becomes a copy.
    std::filesystem::path temporary = path_;
    temporary += ".tmp";

    {
        std::ofstream file(temporary, std::ios::binary | std::ios::trunc);
        if (!file) {
            eng::log::error("Stats: cannot write '{}'", temporary.string());
            return false;
        }
        const std::vector<std::uint8_t> bytes = serialize();
        file.write(reinterpret_cast<const char*>(bytes.data()),
                   static_cast<std::streamsize>(bytes.size()));
        if (!file) {
            eng::log::error("Stats: write to '{}' failed", temporary.string());
            return false;
        }
    }

    std::error_code ec;
    std::filesystem::rename(temporary, path_, ec);
    if (ec) {
        eng::log::error("Stats: could not replace '{}': {}", path_.string(), ec.message());
        std::filesystem::remove(temporary, ec);
        return false;
    }
    return true;
}

PlayerRecord* StatsStore::touch(std::string_view name, std::optional<std::string_view> profile) {
    if (name.empty() || name.size() > kMaxNameLength || (profile && !valid_profile(*profile))) {
        return nullptr;
    }
    auto& rows = profile ? profiles_ : legacy_;
    if (const auto it = rows.find(profile.value_or(name)); it != rows.end()) {
        it->second.name = name;
        return &it->second;
    }
    // The caller may be passing a view into the row about to be evicted.
    PlayerRecord record;
    record.name = name;
    if (profile) {
        record.profile = *profile;
    }
    std::string key = profile ? record.profile : record.name;
    if (rows.size() >= kMaxStatsRecords) {
        rows.erase(std::min_element(rows.begin(), rows.end(), [](const auto& a, const auto& b) {
            return activity(a.second) < activity(b.second);
        }));
    }
    return &rows.emplace(std::move(key), std::move(record)).first->second;
}

void StatsStore::record_kill(std::string_view name, std::string_view profile) {
    if (auto* record = touch(name, profile)) {
        ++record->kills;
    }
}

void StatsStore::record_death(std::string_view name, std::string_view profile) {
    if (auto* record = touch(name, profile)) {
        ++record->deaths;
    }
}

void StatsStore::record_match(std::string_view name, std::string_view profile,
                              std::uint32_t xp_award, std::uint16_t wave, std::uint16_t round,
                              bool escaped) {
    if (auto* record = touch(name, profile)) {
        ++record->matches;
        award_xp(*record, xp_award);
        if (wave <= kMaxSurvivalWave)
            record->best_wave = std::max(record->best_wave, wave);
        if (round <= kMaxZombieRound)
            record->best_round = std::max(record->best_round, round);
        if (escaped && round >= kZombieExfilRound && round <= kMaxZombieRound &&
            (!record->earliest_escape || round < record->earliest_escape))
            record->earliest_escape = round;
    }
}

void StatsStore::record_rating(std::string_view name, std::string_view profile,
                               const SkillRating& rating) {
    if (!valid_rating(rating))
        return;
    // A leaver can have a rated loss without a completed career match.
    const auto updated = rating;  // touch() can evict the source row.
    if (auto* record = touch(name, profile))
        record->rating = updated;
}

void StatsStore::apply_challenges(std::string_view name, std::string_view profile,
                                  const ChallengeProgress& state, std::uint32_t xp_award) {
    if (!state.day || !valid_challenges(state))
        return;
    const auto updated = state;  // touch() can evict the source row.
    auto* record = touch(name, profile);
    if (!record || updated.day < record->challenges.day || updated == record->challenges)
        return;
    record->challenges = updated;
    award_xp(*record, xp_award);
}

bool StatsStore::equip_cosmetics(std::string_view profile, Cosmetics choice) {
    const auto it = profiles_.find(profile);
    if (it == profiles_.end() || !owns_cosmetics(it->second.owned, choice))
        return false;
    it->second.equipped = choice;
    return true;
}

const PlayerRecord* StatsStore::find_profile(std::string_view profile) const {
    const auto it = profiles_.find(profile);
    return it == profiles_.end() ? nullptr : &it->second;
}

void StatsStore::record_kill(std::string_view name) {
    if (auto* record = touch(name, std::nullopt)) {
        ++record->kills;
    }
}

void StatsStore::record_death(std::string_view name) {
    if (auto* record = touch(name, std::nullopt)) {
        ++record->deaths;
    }
}

void StatsStore::record_match(std::string_view name) {
    if (auto* record = touch(name, std::nullopt)) {
        ++record->matches;
    }
}

const PlayerRecord* StatsStore::find(std::string_view name) const {
    const auto it = legacy_.find(name);
    return it == legacy_.end() ? nullptr : &it->second;
}

std::vector<PlayerRecord> StatsStore::top(std::size_t count) const {
    std::vector<PlayerRecord> ordered;
    ordered.reserve(size());
    for (const auto& [key, record] : legacy_) {
        if (name_filter_.rankable_name(record.name))
            ordered.push_back(record);
    }
    for (const auto& [key, record] : profiles_) {
        if (name_filter_.rankable_name(record.name))
            ordered.push_back(record);
    }
    std::sort(ordered.begin(), ordered.end(), [](const PlayerRecord& a, const PlayerRecord& b) {
        if (a.kills != b.kills) {
            return a.kills > b.kills;
        }
        if (a.deaths != b.deaths) {
            return a.deaths < b.deaths;
        }
        return a.name != b.name ? a.name < b.name : a.profile < b.profile;
    });
    if (ordered.size() > count) {
        ordered.resize(count);
    }
    return ordered;
}

std::vector<PlayerRecord> StatsStore::top_waves(std::size_t count) const {
    std::vector<PlayerRecord> ordered;
    for (const auto& [key, record] : profiles_) {
        if (record.best_wave > 0 && name_filter_.rankable_name(record.name))
            ordered.push_back(record);
    }
    std::sort(ordered.begin(), ordered.end(), [](const PlayerRecord& a, const PlayerRecord& b) {
        if (a.best_wave != b.best_wave)
            return a.best_wave > b.best_wave;
        return a.name != b.name ? a.name < b.name : a.profile < b.profile;
    });
    if (ordered.size() > count)
        ordered.resize(count);
    return ordered;
}

std::vector<PlayerRecord> StatsStore::top_rounds(std::size_t count) const {
    std::vector<PlayerRecord> ordered;
    for (const auto& [key, record] : profiles_) {
        if (record.best_round > 0 && name_filter_.rankable_name(record.name))
            ordered.push_back(record);
    }
    std::sort(ordered.begin(), ordered.end(), [](const PlayerRecord& a, const PlayerRecord& b) {
        if (a.best_round != b.best_round)
            return a.best_round > b.best_round;
        return a.name != b.name ? a.name < b.name : a.profile < b.profile;
    });
    if (ordered.size() > count)
        ordered.resize(count);
    return ordered;
}

std::vector<PlayerRecord> StatsStore::top_escapes(std::size_t count) const {
    std::vector<PlayerRecord> ordered;
    for (const auto& [key, record] : profiles_) {
        if (record.earliest_escape > 0 && name_filter_.rankable_name(record.name))
            ordered.push_back(record);
    }
    std::sort(ordered.begin(), ordered.end(), [](const PlayerRecord& a, const PlayerRecord& b) {
        if (a.earliest_escape != b.earliest_escape)
            return a.earliest_escape < b.earliest_escape;
        return a.name != b.name ? a.name < b.name : a.profile < b.profile;
    });
    if (ordered.size() > count)
        ordered.resize(count);
    return ordered;
}

std::vector<PlayerRecord> StatsStore::top_ratings(std::size_t count) const {
    std::vector<PlayerRecord> ordered;
    for (const auto& [key, record] : profiles_) {
        if (rank_tier(record.rating) != RankTier::Unranked &&
            name_filter_.rankable_name(record.name))
            ordered.push_back(record);
    }
    std::sort(ordered.begin(), ordered.end(), [](const PlayerRecord& a, const PlayerRecord& b) {
        if (a.rating.mean != b.rating.mean)
            return a.rating.mean > b.rating.mean;
        return a.name != b.name ? a.name < b.name : a.profile < b.profile;
    });
    if (ordered.size() > count)
        ordered.resize(count);
    return ordered;
}

}  // namespace game
