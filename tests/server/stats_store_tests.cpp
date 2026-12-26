#include "game/server/stats_store.h"
#include "game/server/status.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <limits>
#include <string>
#include <string_view>
#include <vector>

#include "engine/core/sha1.h"
#include "game/shared/challenges.h"
#include "game/shared/cosmetics.h"
#include "game/shared/protocol.h"
#include "game/shared/rating.h"
#include "tests/server/temp_dir.h"

namespace {

using test::TempDir;

// A u32 day, six u16 goals, and parallel u16 counters and u32 dates.
constexpr std::size_t kChallengeStateBytes = 16 + game::kAchievementCount * 6;
// v6 adds a u16 ownership mask and three equipped IDs after the challenges.
constexpr std::size_t kCosmeticBytes = 5;
// v7 adds a u16 best Zombies round after equipment.
constexpr std::size_t kBestRoundBytes = 2;
constexpr std::size_t kEscapeBytes = 2;
constexpr std::size_t kAfterChallenges = kCosmeticBytes + kBestRoundBytes + kEscapeBytes;
constexpr std::size_t kAfterRating = kChallengeStateBytes + kAfterChallenges;

// All compatibility fixtures below have exactly one profile. Versions 5–7
// stored forty counters followed by forty dates, then any newer fields.
void legacy_achievements(std::vector<std::uint8_t>& bytes, std::size_t goals = 40) {
    const auto start = bytes.size() - kAfterRating + 16;
    const auto dates = start + 2 * game::kAchievementCount;
    bytes.erase(bytes.begin() + static_cast<std::ptrdiff_t>(dates + goals * 4),
                bytes.end() - kAfterChallenges);
    bytes.erase(bytes.begin() + static_cast<std::ptrdiff_t>(start + goals * 2),
                bytes.begin() + static_cast<std::ptrdiff_t>(dates));
    bytes.resize(bytes.size() - kEscapeBytes);
}

void write_bytes(const std::filesystem::path& path, const std::vector<std::uint8_t>& bytes) {
    std::ofstream out(path, std::ios::binary | std::ios::trunc);
    out.write(reinterpret_cast<const char*>(bytes.data()),
              static_cast<std::streamsize>(bytes.size()));
}

}  // namespace

TEST_CASE("stats survive a save and reload", "[stats]") {
    TempDir dir;
    const auto path = dir.file("stats.bin");

    {
        game::StatsStore store = game::StatsStore::open(path);
        CHECK(store.healthy());
        CHECK(store.size() == 0);
        store.record_kill("alice");
        store.record_kill("alice");
        store.record_death("alice");
        store.record_match("alice");
        store.record_death("bob");
        REQUIRE(store.save());
    }

    // A whole new process would see exactly this.
    const game::StatsStore reloaded = game::StatsStore::open(path);
    REQUIRE(reloaded.healthy());
    CHECK(reloaded.size() == 2);
    const game::PlayerRecord* alice = reloaded.find("alice");
    REQUIRE(alice != nullptr);
    CHECK(alice->kills == 2);
    CHECK(alice->deaths == 1);
    CHECK(alice->matches == 1);
    CHECK(reloaded.find("bob")->deaths == 1);
    CHECK(reloaded.find("nobody") == nullptr);
}

TEST_CASE("a missing file is a first run, not a failure", "[stats]") {
    TempDir dir;
    const game::StatsStore store = game::StatsStore::open(dir.file("does_not_exist.bin"));
    CHECK(store.healthy());
    CHECK(store.size() == 0);
}

TEST_CASE("version one stats remain independent when profiles reuse a name", "[stats][profile]") {
    TempDir dir;
    const auto path = dir.file("stats.bin");
    // The exact bytes an old server would have written for alice, 3/2/1.
    write_bytes(path, {'F', 'P', 'S', 'S', 'T', 'A', 'T', 0, 1, 0, 1, 0, 0, 0, 5, 'a',
                       'l', 'i', 'c', 'e', 3,   0,   0,   0, 2, 0, 0, 0, 1, 0, 0, 0});
    auto store = game::StatsStore::open(path);
    REQUIRE(store.healthy());
    const auto first = eng::sha1_hex("one");
    const auto second = eng::sha1_hex("two");
    store.record_kill("alice", first);
    store.record_match("alice", first, 200);
    store.record_death("alice", second);
    store.record_match("alice", second, 100);
    REQUIRE(store.save());

    auto loaded = game::StatsStore::open(path);
    REQUIRE(loaded.healthy());
    REQUIRE(loaded.size() == 3);
    const auto board = loaded.top(10);
    REQUIRE(board.size() == 3);
    CHECK(board[0].profile.empty());
    CHECK(board[1].profile == first);
    CHECK(board[2].profile == second);
    const auto* legacy = loaded.find("alice");
    REQUIRE(legacy);
    CHECK(legacy->kills == 3);
    CHECK(legacy->deaths == 2);
    CHECK(legacy->matches == 1);
    CHECK(legacy->xp == 0);

    loaded.record_match("renamed", first, 300);
    REQUIRE(loaded.size() == 3);
    const auto* renamed = loaded.find_profile(first);
    REQUIRE(renamed);
    CHECK(renamed->name == "renamed");
    CHECK(renamed->kills == 1);
    CHECK(renamed->deaths == 0);
    CHECK(renamed->matches == 2);
    CHECK(renamed->xp == 500);
    const auto* other = loaded.find_profile(second);
    REQUIRE(other);
    CHECK(other->name == "alice");
    CHECK(other->kills == 0);
    CHECK(other->deaths == 1);
    CHECK(other->xp == 100);
}

TEST_CASE("version two career profiles gain a best wave without losing XP or legacy rows",
          "[stats][profile][survival]") {
    TempDir dir;
    const auto path = dir.file("stats.bin");
    const auto profile = eng::sha1_hex("old profile");
    // A v2 file with one legacy row, one profile, and no wave field.
    std::vector<std::uint8_t> bytes{'F', 'P', 'S', 'S', 'T', 'A', 'T', 0, 2, 0,   1,   0,   0,
                                    0,   3,   'b', 'o', 'b', 8,   0,   0, 0, 7,   0,   0,   0,
                                    6,   0,   0,   0,   1,   0,   0,   0, 3, 'b', 'o', 'b', 5,
                                    0,   0,   0,   4,   0,   0,   0,   3, 0, 0,   0,   40};
    bytes.insert(bytes.end(), profile.begin(), profile.end());
    bytes.insert(bytes.end(), {0xf4, 1, 0, 0});  // 500 XP
    write_bytes(path, bytes);
    auto store = game::StatsStore::open(path);
    REQUIRE(store.healthy());
    REQUIRE(store.find_profile(profile));
    CHECK(store.find_profile(profile)->best_wave == 0);
    CHECK(store.top_waves(10).empty());
    store.record_match("bob", profile, 80, 12);
    REQUIRE(store.save());
    const auto loaded = game::StatsStore::open(path);
    REQUIRE(loaded.healthy());
    REQUIRE(loaded.find("bob"));
    CHECK(loaded.find("bob")->kills == 8);
    const auto* player = loaded.find_profile(profile);
    REQUIRE(player);
    CHECK(player->kills == 5);
    CHECK(player->deaths == 4);
    CHECK(player->matches == 4);
    CHECK(player->xp == 580);
    CHECK(player->best_wave == 12);
    CHECK(player->rating == game::SkillRating{});

    bytes.pop_back();
    CHECK_FALSE(game::StatsStore::deserialize(bytes));
}

TEST_CASE("v3 profiles start placements from zero and preserve exact skill across restarts",
          "[stats][profile][rating]") {
    const auto profile = eng::sha1_hex("old player");
    // One v3 profile with 30 career matches, 500 XP and a best wave of 11.
    std::vector<std::uint8_t> bytes{'F', 'P', 'S', 'S', 'T', 'A', 'T', 0,   3,   0,   0, 0,
                                    0,   0,   1,   0,   0,   0,   3,   'b', 'o', 'b', 5, 0,
                                    0,   0,   4,   0,   0,   0,   30,  0,   0,   0,   40};
    bytes.insert(bytes.end(), profile.begin(), profile.end());
    bytes.insert(bytes.end(), {0xf4, 1, 0, 0, 11, 0});
    TempDir dir;
    const auto path = dir.file("stats.bin");
    write_bytes(path, bytes);
    auto store = game::StatsStore::open(path);
    REQUIRE(store.healthy());
    REQUIRE(store.find_profile(profile));
    CHECK(store.find_profile(profile)->rating == game::SkillRating{});
    CHECK(store.top_ratings(10).empty());

    const game::SkillRating rating{1582.123456789, 111.987654321, 12};
    store.record_rating("renamed", profile, rating);
    REQUIRE(store.save());
    const auto loaded = game::StatsStore::open(path);
    REQUIRE(loaded.healthy());
    const auto* player = loaded.find_profile(profile);
    REQUIRE(player);
    CHECK(player->name == "renamed");
    CHECK(player->matches == 30);
    CHECK(player->xp == 500);
    CHECK(player->best_wave == 11);
    CHECK(player->rating == rating);
    CHECK(loaded.serialize()[8] == 9);

    bytes.back() = 0xff;
    CHECK_FALSE(game::StatsStore::deserialize(bytes));
}

TEST_CASE("v4 profiles keep ratings, XP and wave when challenges start", "[stats][challenges]") {
    const auto profile = eng::sha1_hex("veteran");
    const game::SkillRating rating{1400.5, 120.5, 10};
    game::StatsStore store;
    store.record_match("name", profile, 150, 12);
    store.record_rating("name", profile, rating);
    // A one-profile v4 file ends immediately after its rating.
    auto bytes = store.serialize();
    REQUIRE(bytes.size() > kAfterRating);
    bytes.resize(bytes.size() - kAfterRating);
    bytes[8] = 4;
    const auto loaded = game::StatsStore::deserialize(bytes);
    REQUIRE(loaded);
    const auto* player = loaded->find_profile(profile);
    REQUIRE(player);
    CHECK(player->rating == rating);
    CHECK(player->xp == 150);
    CHECK(player->best_wave == 12);
    CHECK(player->challenges == game::ChallengeProgress{});
    CHECK(loaded->serialize() == store.serialize());
}

TEST_CASE("v8 keeps its last revive award and starts with no escape", "[stats][zombies][escape]") {
    const auto profile = eng::sha1_hex("medic");
    game::StatsStore store;
    store.record_match("medic", profile, 400, 0, 20);
    game::ChallengeProgress state;
    state.day = 20804;
    state.achievements[43] = game::achievement_definition(43).goal;
    state.earned[43] = state.day - 2;
    store.apply_challenges("medic", profile, state, 350);
    auto bytes = store.serialize();
    legacy_achievements(bytes, 44);
    bytes[8] = 8;
    const auto loaded = game::StatsStore::deserialize(bytes);
    REQUIRE(loaded);
    CHECK(loaded->top_escapes(10).empty());
    CHECK(loaded->serialize() == store.serialize());
}

TEST_CASE("only escapes rank, by earliest round then name and profile",
          "[stats][zombies][escape]") {
    const auto a = eng::sha1_hex("alpha");
    const auto b = eng::sha1_hex("bravo");
    const auto c = eng::sha1_hex("charlie");
    game::StatsStore store;
    store.record_match("alpha", a, 400, 0, 30);
    store.record_match("alpha", a, 400, 0, 14, true);
    CHECK(store.top_escapes(10).empty());
    store.record_match("alpha", a, 400, 0, 19, true);
    store.record_match("alpha", a, 400, 0, 15, true);
    store.record_match("alpha", a, 400, 0, 21, true);
    store.record_match("bravo", b, 400, 0, 15, true);
    store.record_match("charlie", c, 400, 0, 16, true);
    const auto loaded = game::StatsStore::deserialize(store.serialize());
    REQUIRE(loaded);
    const auto rows = loaded->top_escapes(3);
    REQUIRE(rows.size() == 3);
    CHECK(rows[0].profile == a);
    CHECK(rows[0].best_round == 30);
    CHECK(rows[0].earliest_escape == 15);
    CHECK(rows[1].profile == b);
    CHECK(rows[2].profile == c);
    CHECK(loaded->top_escapes(1).size() == 1);
    auto bytes = store.serialize();
    bytes[bytes.size() - 2] = 14;
    CHECK_FALSE(game::StatsStore::deserialize(bytes));
    bytes[bytes.size() - 2] = 31;
    CHECK_FALSE(game::StatsStore::deserialize(bytes));
    bytes.pop_back();
    CHECK_FALSE(game::StatsStore::deserialize(bytes));
}

TEST_CASE("v7 progress preserves a dated last achievement and starts all Zombie goals empty",
          "[stats][zombies]") {
    const auto profile = eng::sha1_hex("old guard");
    game::StatsStore store;
    store.record_match("old guard", profile, 900, 12, 22);
    game::ChallengeProgress state;
    state.day = 20804;
    state.achievements[39] = game::achievement_definition(39).goal;
    state.earned[39] = state.day - 1;
    store.apply_challenges("old guard", profile, state, 100);
    auto bytes = store.serialize();
    legacy_achievements(bytes);
    bytes[8] = 7;
    const auto loaded = game::StatsStore::deserialize(bytes);
    REQUIRE(loaded);
    const auto* player = loaded->find_profile(profile);
    REQUIRE(player);
    CHECK(player->best_round == 22);
    CHECK(player->xp == 1000);
    CHECK(player->challenges == state);
    CHECK(loaded->serialize() == store.serialize());
}

TEST_CASE("v6 profiles keep equipment and start with no Zombies round", "[stats][zombies]") {
    const auto profile = eng::sha1_hex("survivor");
    game::StatsStore store;
    store.record_match("name", profile, 1000, 12);
    store.record_rating("name", profile, {1400.5, 120.5, 10});
    const game::Cosmetics choice{1, 1, 1};
    REQUIRE(store.equip_cosmetics(profile, choice));
    // A one-profile v6 file ends immediately after its equipment.
    auto bytes = store.serialize();
    REQUIRE(bytes.size() > kBestRoundBytes);
    legacy_achievements(bytes);
    bytes.resize(bytes.size() - kBestRoundBytes);
    bytes[8] = 6;
    const auto loaded = game::StatsStore::deserialize(bytes);
    REQUIRE(loaded);
    const auto* player = loaded->find_profile(profile);
    REQUIRE(player);
    CHECK(player->xp == 1000);
    CHECK(player->equipped == choice);
    CHECK(player->best_wave == 12);
    CHECK(player->best_round == 0);
    CHECK(loaded->top_rounds(10).empty());
    CHECK(loaded->serialize() == store.serialize());

    // Truncation inside the round is still rejected with the new trailing field.
    auto cut = store.serialize();
    cut.resize(cut.size() - kEscapeBytes - 1);
    CHECK_FALSE(game::StatsStore::deserialize(cut));
    // So is a round no run can reach.
    auto bad = store.serialize();
    bad[bad.size() - kEscapeBytes - 2] = 0xe8;  // 1000
    bad[bad.size() - kEscapeBytes - 1] = 0x03;
    CHECK_FALSE(game::StatsStore::deserialize(bad));
}

TEST_CASE("Zombies ranks each profile's best round apart from Survival waves",
          "[stats][profile][zombies][status]") {
    game::StatsStore store;
    const std::string a(40, 'a');
    const std::string b(40, 'b');
    store.record_match("waves only", eng::sha1_hex("waves"), 10, 9);
    store.record_match("tie", b, 10, 0, 7);
    store.record_match("tie", a, 10, 0, 7);
    store.record_match("tie", a, 10, 0, 3);  // A worse run keeps the best.
    store.record_match("champ", eng::sha1_hex("champ"), 10, 0, game::kMaxZombieRound);
    store.record_match("impossible", eng::sha1_hex("x"), 10, 0, game::kMaxZombieRound + 1);
    const auto board = store.top_rounds(10);
    REQUIRE(board.size() == 3);
    CHECK(board[0].name == "champ");
    CHECK(board[0].best_round == game::kMaxZombieRound);
    CHECK(board[1].profile == a);
    CHECK(board[1].best_round == 7);
    CHECK(board[2].profile == b);
    CHECK(store.top_rounds(0).empty());
    CHECK(store.top_waves(10).size() == 1);
    const auto json = game::leaderboard_json(store, game::MatchMode::Zombies);
    CHECK(
        json.starts_with(R"([{"name":"champ","kills":0,"deaths":0,"matches":1,"best_round":999})"));
    CHECK_FALSE(json.contains("waves only"));
    CHECK_FALSE(json.contains("best_wave"));
    CHECK_FALSE(game::leaderboard_json(store, game::MatchMode::Survival).contains("best_round"));
}

TEST_CASE("v5 profiles unlock cosmetics from past XP and keep equipped art after a restart",
          "[stats][cosmetics]") {
    const auto profile = eng::sha1_hex("veteran");
    const game::SkillRating rating{1540.5, 100.25, 12};
    game::ChallengeProgress state;
    state.day = 20'000;
    state.challenges[1] = 1;
    game::StatsStore original;
    original.record_kill("legacy");
    original.record_match("veteran", profile, 3899, 11);
    original.record_rating("veteran", profile, rating);
    original.apply_challenges("veteran", profile, state, 100);
    auto bytes = original.serialize();
    REQUIRE(bytes.size() > kAfterChallenges);
    legacy_achievements(bytes);
    bytes.resize(bytes.size() - kCosmeticBytes - kBestRoundBytes);
    bytes[8] = 5;
    TempDir dir;
    const auto path = dir.file("v5.bin");
    write_bytes(path, bytes);
    auto store = game::StatsStore::open(path);
    REQUIRE(store.healthy());
    REQUIRE(store.find("legacy"));
    const auto* loaded = store.find_profile(profile);
    REQUIRE(loaded);
    CHECK(loaded->xp == 3999);
    CHECK(loaded->rating == rating);
    CHECK(loaded->best_wave == 11);
    CHECK(loaded->challenges == state);
    CHECK(loaded->owned == game::earned_cosmetics(3999));
    CHECK(loaded->equipped == game::Cosmetics{});
    CHECK_FALSE(store.equip_cosmetics("", {1, 0, 0}));
    CHECK_FALSE(store.equip_cosmetics(profile, {1, 2, 1}));
    CHECK_FALSE(store.equip_cosmetics(profile, {255, 1, 1}));
    CHECK(store.serialize() == original.serialize());
    state.challenges[2] = 1;
    store.apply_challenges("veteran", profile, state, 1);
    CHECK(loaded->owned == game::earned_cosmetics(4000));
    const game::Cosmetics choice{1, 2, 2};
    REQUIRE(store.equip_cosmetics(profile, choice));
    REQUIRE(store.save());
    const auto restarted = game::StatsStore::open(path);
    REQUIRE(restarted.healthy());
    REQUIRE(restarted.find_profile(profile));
    CHECK(restarted.find_profile(profile)->equipped == choice);
    CHECK(restarted.serialize() == store.serialize());
}

TEST_CASE("stats files reject forged inventories, unearned choices and truncated equipment",
          "[stats][cosmetics]") {
    game::StatsStore store;
    const auto profile = eng::sha1_hex("new");
    store.record_match("new", profile, 1000);
    REQUIRE(store.equip_cosmetics(profile, {1, 1, 1}));
    const auto bytes = store.serialize();
    REQUIRE(bytes.size() > kAfterChallenges);
    const auto start = bytes.size() - kAfterChallenges;
    for (std::size_t index = start; index < start + kCosmeticBytes; ++index) {
        auto bad = bytes;
        bad[index] = 2;
        CHECK_FALSE(game::StatsStore::deserialize(bad));
        bad.resize(index);
        CHECK_FALSE(game::StatsStore::deserialize(bad));
    }
    auto forged = bytes;
    forged[start] |= 2;  // An extra earned bit must agree with XP even if unused.
    CHECK_FALSE(game::StatsStore::deserialize(forged));
}

TEST_CASE("challenge rewards survive restart, pay once and saturate career XP",
          "[stats][challenges]") {
    TempDir dir;
    const auto path = dir.file("stats.bin");
    const auto profile = eng::sha1_hex("one");
    const auto other = eng::sha1_hex("two");
    auto store = game::StatsStore::open(path);
    store.record_match("player", profile, 120);
    store.record_match("player", other, 90);
    game::ChallengeProgress state;
    state.day = 20'000;
    state.challenges[1] = 1;
    state.challenges[5] = 1;
    state.achievements[43] = game::achievement_definition(43).goal;
    state.earned[43] = state.day;
    store.apply_challenges("renamed", profile, state, 200);
    REQUIRE(store.save());

    auto loaded = game::StatsStore::open(path);
    REQUIRE(loaded.healthy());
    const auto* player = loaded.find_profile(profile);
    REQUIRE(player);
    CHECK(player->name == "renamed");
    CHECK(player->challenges == state);
    CHECK(player->xp == 320);
    CHECK(player->matches == 1);
    REQUIRE(loaded.find_profile(other));
    CHECK(loaded.find_profile(other)->xp == 90);
    CHECK(loaded.find_profile(other)->challenges == game::ChallengeProgress{});
    loaded.apply_challenges("renamed", profile, state, 200);
    CHECK(player->xp == 320);

    constexpr auto max = std::numeric_limits<std::uint32_t>::max();
    loaded.record_match("renamed", profile, max - 321);
    state.achievements[0] = game::achievement_definition(0).goal;
    state.earned[0] = state.day;
    loaded.apply_challenges("renamed", profile, state, 100);
    CHECK(player->xp == max);
    CHECK(player->challenges == state);
}

TEST_CASE("invalid challenge counters and dates cannot update a profile or load from disk",
          "[stats][challenges]") {
    const auto profile = eng::sha1_hex("player");
    game::StatsStore store;
    store.record_match("player", profile, 120);
    const auto bytes = store.serialize();
    REQUIRE(bytes.size() > kAfterRating);
    game::ChallengeProgress state;
    state.day = 20'000;
    store.apply_challenges("player", "", state, 100);
    store.apply_challenges("renamed", profile, {}, 100);
    state.earned[0] = state.day;
    store.apply_challenges("renamed", profile, state, 100);
    CHECK(store.serialize() == bytes);

    const auto start = bytes.size() - kAfterRating;
    auto bad = bytes;
    bad[start + 4] = 1;  // A challenge count with no rotation date.
    CHECK_FALSE(game::StatsStore::deserialize(bad));
    bad[start] = 1;
    bad[start + 4] = 0xff;
    bad[start + 5] = 0xff;
    CHECK_FALSE(game::StatsStore::deserialize(bad));
    bad = bytes;
    bad[start] = 1;
    bad[start + kChallengeStateBytes - 1] = 1;  // Achievement date beyond the rotation date.
    CHECK_FALSE(game::StatsStore::deserialize(bad));
    for (std::size_t cut = 1; cut <= kChallengeStateBytes; ++cut) {
        bad.resize(bytes.size() - kAfterChallenges - cut);
        CHECK_FALSE(game::StatsStore::deserialize(bad));
    }
}

TEST_CASE("invalid skills cannot change a profile or enter through the stats file",
          "[stats][profile][rating]") {
    const auto profile = eng::sha1_hex("player");
    game::StatsStore store;
    store.record_rating("player", profile, {1300.0, 120.0, 10});
    const auto bytes = store.serialize();
    store.record_rating("renamed", profile, {std::numeric_limits<double>::quiet_NaN(), 120.0, 10});
    store.record_rating("renamed", profile, {1450.0, 0.0, 10});
    store.record_rating("legacy", "", {1450.0, 120.0, 10});
    CHECK(store.serialize() == bytes);

    // Mean and deviation as f64s, then a u32 match count, precede the v5 counters.
    REQUIRE(bytes.size() > kAfterRating + 20);
    auto bad = bytes;
    std::fill_n(bad.end() - kAfterRating - 20, 8, 0xff);  // NaN
    CHECK_FALSE(game::StatsStore::deserialize(bad));
    bad = bytes;
    std::fill_n(bad.end() - kAfterRating - 12, 8, 0);  // zero deviation
    CHECK_FALSE(game::StatsStore::deserialize(bad));
    bad = bytes;
    for (std::size_t missing = 1; missing <= 20; ++missing) {
        bad.resize(bytes.size() - kAfterRating - missing);
        CHECK_FALSE(game::StatsStore::deserialize(bad));
    }
}

TEST_CASE("rating order excludes placements and shows only names and tiers on HTTP",
          "[stats][profile][rating][status]") {
    game::StatsStore store;
    store.record_kill("legacy");
    store.record_rating("new", eng::sha1_hex("new"), {2111.0, 90.0, 9});
    CHECK(game::ratings_json(store) == "[]");
    const std::string a(40, 'a');
    const std::string b(40, 'b');
    store.record_rating("tie", b, {1500.0, 115.0, 11});
    store.record_rating("tie", a, {1500.0, 130.0, 10});
    store.record_rating("zo\"e", eng::sha1_hex("winner"), {1511.0, 120.0, 10});
    store.record_rating("amy", eng::sha1_hex("first"), {1500.0, 120.0, 10});
    const auto board = store.top_ratings(10);
    REQUIRE(board.size() == 4);
    CHECK(board[0].name == "zo\"e");
    CHECK(board[1].name == "amy");
    CHECK(board[2].profile == a);
    CHECK(board[3].profile == b);
    CHECK(store.top_ratings(0).empty());
    CHECK(store.top_ratings(1).front().name == "zo\"e");
    CHECK(store.top(1).front().name == "legacy");
    CHECK(game::ratings_json(store) ==
          R"([{"name":"zo\"e","tier":"Gold"},{"name":"amy","tier":"Gold"},)"
          R"({"name":"tie","tier":"Gold"},{"name":"tie","tier":"Gold"}])");
}

TEST_CASE("Survival ranks each profile's best completed run and keeps career order separate",
          "[stats][profile][survival][status]") {
    game::StatsStore store;
    const std::string a(40, 'a');
    const std::string b(40, 'b');
    store.record_kill("legacy");
    store.record_match("no run", eng::sha1_hex("none"), 50);
    store.record_match("renamed", b, 10, 6);
    store.record_match("tie", b, 10, 3);
    store.record_match("tie", a, 10, 6);
    store.record_match("tie", a, 10);
    store.record_match("champ", eng::sha1_hex("champ"), 10, game::kMaxSurvivalWave);
    const auto board = store.top_waves(10);
    REQUIRE(board.size() == 3);
    CHECK(board[0].name == "champ");
    CHECK(board[0].best_wave == game::kMaxSurvivalWave);
    CHECK(board[1].profile == a);
    CHECK(board[1].best_wave == 6);
    CHECK(board[2].profile == b);
    CHECK(board[2].best_wave == 6);
    CHECK(store.top_waves(0).empty());
    CHECK(store.top_waves(1).front().name == "champ");
    CHECK(store.top(1).front().name == "legacy");
    const auto json = game::leaderboard_json(store, game::MatchMode::Survival);
    CHECK(json.starts_with(
        R"([{"name":"champ","kills":0,"deaths":0,"matches":1,"best_wave":32000})"));
    CHECK_FALSE(json.contains("legacy"));
    CHECK_FALSE(json.contains("no run"));
    CHECK_FALSE(json.contains(a));
    CHECK_FALSE(game::leaderboard_json(store).contains("best_wave"));
}

TEST_CASE("stats persist only profile digests and keep them off HTTP", "[stats][profile]") {
    game::StatsStore store;
    constexpr std::string_view token = "0123456789abcdef0123456789abcdef";
    const auto digest = eng::sha1_hex(token);
    store.record_kill("alice", digest);
    const auto bytes = store.serialize();
    const std::string contents(bytes.begin(), bytes.end());
    CHECK(contents.contains(digest));
    CHECK_FALSE(contents.contains(token));
    CHECK_FALSE(game::leaderboard_json(store).contains(digest));
    CHECK(store.find("alice") == nullptr);

    // An invalid profile must never route an update to a legacy row.
    store.record_kill("alice", token);
    store.record_death("alice", std::string(40, 'A'));
    store.record_match("alice", "", 250);
    CHECK(store.serialize() == bytes);

    auto bad = bytes;
    const auto offset = contents.find(digest);
    REQUIRE(offset != std::string::npos);
    bad[offset] = 'x';
    CHECK_FALSE(game::StatsStore::deserialize(bad));
    bad = bytes;
    bad.pop_back();
    CHECK_FALSE(game::StatsStore::deserialize(bad));
}

TEST_CASE("tied profiles have a stable order and duplicate digests are corrupt",
          "[stats][profile]") {
    game::StatsStore store;
    const std::string a(40, 'a');
    const std::string b(40, 'b');
    store.record_death("tie", b);
    store.record_death("tie", a);
    const auto board = store.top(2);
    REQUIRE(board.size() == 2);
    CHECK(board[0].profile == a);
    CHECK(board[1].profile == b);
    auto bytes = store.serialize();
    const auto pos = std::search(bytes.begin(), bytes.end(), b.begin(), b.end());
    REQUIRE(pos != bytes.end());
    std::copy(a.begin(), a.end(), pos);
    CHECK_FALSE(game::StatsStore::deserialize(bytes));
}

TEST_CASE("new profiles cannot evict old names or roll career XP over", "[stats][profile]") {
    game::StatsStore store;
    store.record_kill("legacy");
    const auto veteran = eng::sha1_hex("veteran");
    const auto leaver = eng::sha1_hex("leaver");
    store.record_rating("leaver", leaver, {1100.0, 100.0, 10});
    constexpr auto max = std::numeric_limits<std::uint32_t>::max();
    store.record_match("veteran", veteran, max - 1);
    store.record_match("veteran", veteran, 100);
    for (std::size_t i = 0; i < game::kMaxStatsRecords + 10; ++i) {
        store.record_death("guest", eng::sha1_hex(std::to_string(i)));
    }
    CHECK(store.size() == game::kMaxStatsRecords + 1);
    REQUIRE(store.find_profile(veteran));
    CHECK(store.find_profile(veteran)->xp == max);
    REQUIRE(store.find_profile(leaver));
    CHECK(store.find_profile(leaver)->rating.matches == 10);
    REQUIRE(store.find("legacy"));
    CHECK(store.find("legacy")->kills == 1);
}

// The property that matters most, because getting it wrong turns one bad read
// into permanent loss: a file that cannot be parsed must not be overwritten.
TEST_CASE("a corrupt file is preserved, not silently replaced", "[stats]") {
    TempDir dir;
    const auto path = dir.file("stats.bin");

    const std::vector<std::uint8_t> garbage{'n', 'o', 't', ' ', 's', 't', 'a', 't', 's'};
    write_bytes(path, garbage);

    game::StatsStore store = game::StatsStore::open(path);
    CHECK_FALSE(store.healthy());
    CHECK(store.size() == 0);

    // It still plays -- recording works, the server does not care.
    store.record_kill("alice");
    // ...but it refuses to write over what it could not read.
    CHECK_FALSE(store.save());

    std::ifstream check(path, std::ios::binary);
    const std::vector<std::uint8_t> still{std::istreambuf_iterator<char>(check),
                                          std::istreambuf_iterator<char>()};
    CHECK(still == garbage);
}

// Every field is attacker-influenced once this file is on a server someone
// else can reach, and a declared count is an allocation request.
TEST_CASE("hostile stats files are rejected rather than parsed", "[stats]") {
    game::StatsStore store;
    store.record_kill("alice");
    const std::vector<std::uint8_t> good = store.serialize();
    REQUIRE(game::StatsStore::deserialize(good).has_value());

    SECTION("empty") {
        CHECK_FALSE(game::StatsStore::deserialize({}).has_value());
    }

    SECTION("wrong magic") {
        std::vector<std::uint8_t> bad = good;
        bad[0] = 'X';
        CHECK_FALSE(game::StatsStore::deserialize(bad).has_value());
    }

    SECTION("wrong version") {
        std::vector<std::uint8_t> bad = good;
        bad[8] = 0xFF;
        CHECK_FALSE(game::StatsStore::deserialize(bad).has_value());
    }

    SECTION("a count far beyond the cap is not an allocation request") {
        std::vector<std::uint8_t> bad = good;
        for (std::size_t i = 10; i < 14; ++i) {
            bad[i] = 0xFF;  // ~4 billion records
        }
        CHECK_FALSE(game::StatsStore::deserialize(bad).has_value());
    }

    SECTION("truncated mid-record") {
        for (std::size_t cut = 1; cut < good.size(); ++cut) {
            std::vector<std::uint8_t> bad{good.begin(), good.begin() + static_cast<long>(cut)};
            CHECK_FALSE(game::StatsStore::deserialize(bad).has_value());
        }
    }

    SECTION("trailing junk") {
        std::vector<std::uint8_t> bad = good;
        bad.push_back(0);
        CHECK_FALSE(game::StatsStore::deserialize(bad).has_value());
    }
}

// Names are unauthenticated and free to invent, so without a bound the file
// grows for as long as someone keeps joining under new ones.
TEST_CASE("the store is bounded, and keeps the players who actually played", "[stats]") {
    game::StatsStore store;

    // One real player with a real record.
    for (int i = 0; i < 50; ++i) {
        store.record_kill("veteran");
    }
    // Then a flood of throwaway names, well past the cap.
    for (std::size_t i = 0; i < game::kMaxStatsRecords * 2; ++i) {
        store.record_death("spam" + std::to_string(i));
    }

    CHECK(store.size() <= game::kMaxStatsRecords);
    // The player with 50 kills outlived the flood; eviction is by activity,
    // not by arrival order.
    const game::PlayerRecord* veteran = store.find("veteran");
    REQUIRE(veteran != nullptr);
    CHECK(veteran->kills == 50);
}

TEST_CASE("the leaderboard is ordered and stable", "[stats]") {
    game::StatsStore store;
    store.record_kill("low");
    for (int i = 0; i < 5; ++i) {
        store.record_kill("high");
    }
    for (int i = 0; i < 5; ++i) {
        store.record_kill("tied_more_deaths");
    }
    store.record_death("tied_more_deaths");

    const std::vector<game::PlayerRecord> top = store.top(10);
    REQUIRE(top.size() == 3);
    CHECK(top[0].name == "high");              // most kills
    CHECK(top[1].name == "tied_more_deaths");  // same kills, more deaths
    CHECK(top[2].name == "low");

    // Truncation asks for the best, not an arbitrary slice.
    const std::vector<game::PlayerRecord> best = store.top(1);
    REQUIRE(best.size() == 1);
    CHECK(best[0].name == "high");

    // Serialization is order-independent: two stores built differently but
    // holding the same records must produce identical bytes, or a diff of the
    // file is noise and equality is untestable.
    game::StatsStore other;
    other.record_death("tied_more_deaths");
    for (int i = 0; i < 5; ++i) {
        other.record_kill("tied_more_deaths");
    }
    store.record_kill("zzz");
    other.record_kill("zzz");
    for (int i = 0; i < 5; ++i) {
        other.record_kill("high");
    }
    other.record_kill("low");
    CHECK(store.serialize() == other.serialize());
}

TEST_CASE("HTTP leaderboard uses career order and stops at ten names", "[stats][status]") {
    game::StatsStore stats;
    // Excluded legacy and profile leaders must not consume any of the ten places.
    for (int i = 0; i < 15; ++i) {
        stats.record_kill("SAGGIN");
        stats.record_kill("player", eng::sha1_hex("guest"));
    }
    for (int i = 0; i < 12; ++i)
        for (int kill = 0; kill <= i; ++kill)
            stats.record_kill("p" + std::to_string(i));
    const auto json = game::leaderboard_json(stats);
    CHECK(json.starts_with(R"([{"name":"p11","kills":12,"deaths":0,"matches":0})"));
    CHECK(json.ends_with(R"({"name":"p2","kills":3,"deaths":0,"matches":0}])"));
    CHECK_FALSE(json.contains(R"("p1")"));
    CHECK_FALSE(json.contains(R"("p0")"));
}

TEST_CASE("saved guest and blocked profiles keep progress off every public board",
          "[stats][status][moderation]") {
    game::StatsStore store;
    for (const auto name : {"NIGGA", "Player 3", "PLAYER", "SmokeTest"}) {
        const auto id = eng::sha1_hex(name);
        store.record_match(name, id, 90, 8, 15, true);
        store.record_rating(name, id, {1600.0, 110.0, 11});
        store.record_kill(name, id);
    }
    store.record_kill("SAGGIN");
    store.record_kill("player");
    store.record_match("smoketest");
    const auto bytes = store.serialize();
    auto loaded = game::StatsStore::deserialize(bytes);
    REQUIRE(loaded);
    CHECK(game::leaderboard_json(*loaded) == "[]");
    CHECK(game::leaderboard_json(*loaded, game::MatchMode::Survival) == "[]");
    CHECK(game::leaderboard_json(*loaded, game::MatchMode::Zombies) == "[]");
    CHECK(game::ratings_json(*loaded) == "[]");
    CHECK(loaded->top_escapes(10).empty());
    CHECK(loaded->serialize() == bytes);

    // A custom name makes only that profile eligible at its next stat update.
    loaded->record_kill("PlayerOne", eng::sha1_hex("PLAYER"));
    const auto rows = loaded->top(10);
    REQUIRE(rows.size() == 1);
    CHECK(rows.front().name == "PlayerOne");
    CHECK(rows.front().kills == 2);
    CHECK(rows.front().xp == 90);
    CHECK(loaded->top_waves(10).size() == 1);
    CHECK(loaded->top_rounds(10).size() == 1);
    CHECK(loaded->top_escapes(10).size() == 1);
    CHECK(loaded->top_ratings(10).size() == 1);
    CHECK(loaded->size() == 7);
}
