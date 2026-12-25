#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <string_view>

#include "game/client/announcer.h"
#include "game/shared/protocol.h"

namespace {
using game::Announcer;
using game::MatchMode;
using game::MatchPhase;
using game::MusicCue;
using game::ObjectiveKind;
using game::RoundPhase;
using game::RoundReason;
using game::Team;
using enum game::Announcement;

Announcer playing(MatchMode mode, Team team = Team::A, std::uint8_t id = 4) {
    Announcer announcer;
    announcer.observe(mode, MatchPhase::Warmup, 5, {}, team, id);
    REQUIRE_FALSE(announcer.next());
    announcer.observe(mode, MatchPhase::Playing, 90, {}, team, id);
    REQUIRE(announcer.next() == MatchStart);
    announcer.advance(1.0f);
    return announcer;
}

TEST_CASE("Each announcement has a distinct key and the right stinger", "[announcer]") {
    using game::announcement_info;
    constexpr auto count = static_cast<std::size_t>(Count);
    std::array<std::string_view, count> keys{};
    for (std::size_t i = 0; i < count; ++i) {
        const auto info = announcement_info(static_cast<game::Announcement>(i));
        CHECK(info.priority > 0);
        CHECK_FALSE(info.key.empty());
        for (const auto key : keys)
            CHECK(key != info.key);
        keys[i] = info.key;
    }
    CHECK(announcement_info(MatchStart).music == MusicCue::MatchStart);
    CHECK(announcement_info(LastMinute).music == MusicCue::LastMinute);
    CHECK(announcement_info(RoundWon).music == MusicCue::RoundWon);
    CHECK(announcement_info(RoundLost).music == MusicCue::RoundLost);
    CHECK(announcement_info(Victory).music == MusicCue::Victory);
    CHECK(announcement_info(Defeat).music == MusicCue::Defeat);
    CHECK(announcement_info(Draw).music == MusicCue::None);
    CHECK(announcement_info(OurFlagTaken).music == MusicCue::None);
    CHECK(announcement_info(Count).key.empty());
}

TEST_CASE("Flag announcements track ownership, including automatic returns", "[announcer]") {
    constexpr std::array kinds{ObjectiveKind::Taken, ObjectiveKind::Dropped,
                               ObjectiveKind::Returned, ObjectiveKind::Captured};
    constexpr std::array ours{OurFlagTaken, OurFlagDropped, OurFlagReturned, OurFlagCaptured};
    constexpr std::array theirs{EnemyFlagTaken, EnemyFlagDropped, EnemyFlagReturned,
                                EnemyFlagCaptured};
    for (const auto team : {Team::A, Team::B}) {
        auto announcer = playing(MatchMode::Ctf, team);
        for (std::size_t i = 0; i < kinds.size(); ++i) {
            announcer.objective({kinds[i], static_cast<std::uint8_t>(Team::A)});
            CHECK(announcer.next() == (team == Team::A ? ours[i] : theirs[i]));
            announcer.advance(1.0f);
            announcer.objective({kinds[i], static_cast<std::uint8_t>(Team::B)});
            CHECK(announcer.next() == (team == Team::B ? ours[i] : theirs[i]));
            announcer.advance(1.0f);
        }
    }
}

TEST_CASE("Point and hill calls respect mode, team and observer context", "[announcer]") {
    auto announcer = playing(MatchMode::Domination);
    announcer.objective({ObjectiveKind::HillChanged});
    announcer.objective({ObjectiveKind::Confirmed});
    announcer.objective({ObjectiveKind::Promoted});
    CHECK_FALSE(announcer.next());
    announcer.objective({ObjectiveKind::PointCaptured, 2, 1, Team::A});
    CHECK(announcer.next() == OurPointCaptured);
    announcer.advance(1.0f);
    announcer.objective({ObjectiveKind::PointCaptured, 0, 1, Team::B});
    CHECK(announcer.next() == EnemyPointCaptured);

    auto spectator = playing(MatchMode::Domination, Team::A, game::kNoPlayer);
    spectator.objective({ObjectiveKind::PointCaptured, 2, 1, Team::A});
    CHECK_FALSE(spectator.next());
    spectator = playing(MatchMode::Hardpoint, Team::A, game::kNoPlayer);
    spectator.objective({ObjectiveKind::HillChanged});
    CHECK(spectator.next() == HillMoved);
}

TEST_CASE("The busiest objective wins priority and stale chatter expires", "[announcer]") {
    auto announcer = playing(MatchMode::Ctf);
    announcer.objective({ObjectiveKind::Dropped, 0});
    announcer.objective({ObjectiveKind::Captured, 1});
    CHECK(announcer.next() == EnemyFlagCaptured);
    CHECK_FALSE(announcer.next());
    announcer.advance(0.4f);
    CHECK_FALSE(announcer.next());
    // A return supersedes the pending drop, even when another line is playing.
    announcer.objective({ObjectiveKind::Returned, 0});
    announcer.advance(0.5f);
    CHECK(announcer.next() == OurFlagReturned);
    announcer.advance(1.0f);
    CHECK_FALSE(announcer.next());
    announcer.objective({ObjectiveKind::Returned, 0});
    CHECK_FALSE(announcer.next());
    announcer.objective({ObjectiveKind::Taken, 0});
    announcer.advance(4.0f);
    CHECK_FALSE(announcer.next());
    announcer.objective({ObjectiveKind::Returned, 0});
    CHECK(announcer.next() == OurFlagReturned);
}

TEST_CASE("Missing voice clips leave room for other calls and keep their music", "[announcer]") {
    Announcer announcer;
    announcer.set_voice_available(MatchStart, false);
    announcer.set_voice_available(OurFlagTaken, false);
    announcer.reset();
    announcer.observe(MatchMode::Ctf, MatchPhase::Playing, 90, {}, Team::A, 4);
    CHECK(announcer.next() == MatchStart);
    announcer.advance(1.0f);
    announcer.objective({ObjectiveKind::Taken, 0});
    announcer.objective({ObjectiveKind::Dropped, 1});
    CHECK(announcer.next() == EnemyFlagDropped);
    announcer.advance(1.0f);
    CHECK_FALSE(announcer.next());
    announcer.set_voice_available(OurFlagTaken, true);
    announcer.objective({ObjectiveKind::Taken, 0});
    CHECK(announcer.next() == OurFlagTaken);
}

TEST_CASE("Only a live countdown crossing warns, even across a skipped second", "[announcer]") {
    auto announcer = playing(MatchMode::Tdm);
    const auto time = [&](std::uint16_t seconds) {
        announcer.observe(MatchMode::Tdm, MatchPhase::Playing, seconds, {}, Team::A, 4);
    };
    time(61);
    CHECK_FALSE(announcer.next());
    time(59);
    CHECK(announcer.next() == LastMinute);
    announcer.advance(6.0f);
    time(59);
    time(61);
    time(60);
    CHECK_FALSE(announcer.next());
    announcer.observe(MatchMode::Tdm, MatchPhase::Warmup, 70, {}, Team::A, 4);
    time(120);
    CHECK(announcer.next() == MatchStart);
    announcer.advance(1.0f);
    time(60);
    CHECK(announcer.next() == LastMinute);
    for (const auto mode : {MatchMode::Survival, MatchMode::Zombies}) {
        auto coop = playing(mode);
        coop.observe(mode, MatchPhase::Playing, 50, {}, Team::A, 4);
        CHECK_FALSE(coop.next());
    }
}

TEST_CASE("Search uses snapshot transitions for live, last minute, plant, defuse and outcome",
          "[announcer]") {
    auto announcer = playing(MatchMode::Search);
    game::RoundView round;
    const auto update = [&] {
        announcer.observe(MatchMode::Search, MatchPhase::Playing, 0, round, Team::A, 4);
        announcer.advance(1.0f);
    };
    round.phase = RoundPhase::Live;
    round.ticks = 115 * 60;
    update();
    CHECK(announcer.next() == RoundStart);
    round.ticks = 3599;
    update();
    CHECK(announcer.next() == LastMinute);
    round.phase = RoundPhase::Planted;
    update();
    CHECK(announcer.next() == BombPlanted);
    update();
    CHECK_FALSE(announcer.next());
    round.phase = RoundPhase::Result;
    round.reason = RoundReason::Defused;
    round.winner = Team::B;
    update();
    CHECK(announcer.next() == BombDefused);
    update();
    CHECK(announcer.next() == RoundLost);
    update();
    CHECK_FALSE(announcer.next());
    round.number = 2;
    round.phase = RoundPhase::Live;
    round.ticks = 3900;
    update();
    CHECK(announcer.next() == RoundStart);
    round.ticks = 3600;
    update();
    CHECK(announcer.next() == LastMinute);
    round.phase = RoundPhase::Result;
    round.reason = RoundReason::Timeout;
    round.winner = Team::A;
    update();
    CHECK(announcer.next() == RoundWon);
}

TEST_CASE("A tied Duel round never credits the placeholder winning team", "[announcer]") {
    for (const auto reason : {RoundReason::Draw, RoundReason::Timeout}) {
        auto announcer = playing(MatchMode::Duel);
        game::RoundView round;
        round.phase = RoundPhase::Result;
        round.reason = reason;
        announcer.observe(MatchMode::Duel, MatchPhase::Playing, 2, round, Team::A, 4);
        CHECK(announcer.next() == Draw);
    }
}

TEST_CASE("A delayed match summary replaces queued calls and announces the player's actual result",
          "[announcer]") {
    const auto outcome = [](MatchMode mode, std::uint8_t id, std::uint8_t winner) {
        auto announcer = playing(mode, Team::B, id);
        announcer.objective({ObjectiveKind::Taken, 0});
        announcer.observe(mode, MatchPhase::Ended, 10, {}, Team::B, id);
        CHECK_FALSE(announcer.next());
        game::MatchSummaryMsg summary;
        summary.winner = winner;
        summary.exfil_complete = mode == MatchMode::Zombies;
        summary.escaped_mask = 1u << 4;
        announcer.observe(mode, MatchPhase::Ended, 9, {}, Team::B, id, &summary);
        const auto result = announcer.next();
        announcer.advance(5.0f);
        announcer.observe(mode, MatchPhase::Ended, 8, {}, Team::B, id, &summary);
        CHECK_FALSE(announcer.next());
        return result;
    };
    CHECK(outcome(MatchMode::Ctf, 4, 1) == Victory);
    CHECK(outcome(MatchMode::Tdm, 4, 0) == Defeat);
    CHECK(outcome(MatchMode::Infected, 4, 1) == Victory);
    CHECK(outcome(MatchMode::Ffa, 4, 4) == Victory);
    CHECK(outcome(MatchMode::Oitc, 4, 1) == Defeat);
    CHECK(outcome(MatchMode::GunGame, 4, game::kNoPlayer) == Draw);
    CHECK(outcome(MatchMode::Zombies, 4, 0) == Victory);
    CHECK(outcome(MatchMode::Zombies, 3, 0) == Defeat);
    CHECK_FALSE(outcome(MatchMode::Tdm, game::kNoPlayer, 0));
}
}  // namespace
