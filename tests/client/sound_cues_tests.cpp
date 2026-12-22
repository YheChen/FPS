#include "game/client/sound_cues.h"

#include <algorithm>
#include <array>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <cstdint>
#include <numbers>
#include <optional>
#include <string_view>
#include <vector>

#include <glm/glm.hpp>

#include "engine/audio/nearest_sounds.h"
#include "game/client/footfall_audio.h"
#include "game/client/zombie_audio.h"
#include "game/client/zombie_tracks.h"
#include "game/shared/map_markers.h"
#include "game/shared/protocol.h"
#include "game/shared/zombies.h"

namespace {
using eng::PlayingSound;
using eng::SoundKind;

TEST_CASE("Cues exclude silent, out-of-range, unpositioned and unrelated sounds", "[audio][cues]") {
    const std::array sources{PlayingSound{{0, 0, -5}, 0.4f, SoundKind::Footstep, 4.0f},
                             PlayingSound{{0, 0, -61}, 0.9f, SoundKind::Gunfire, 60.0f},
                             PlayingSound{{1, 0, 0}, 0.0f, SoundKind::Gunfire, 60.0f},
                             PlayingSound{{0, 0, -1}, 1.0f, SoundKind::Other, 60.0f},
                             PlayingSound{{0, 1, 0}, 0.1f, SoundKind::Footstep, 4.0f}};
    const auto cues = game::sound_cues(sources, {}, 0.0f);
    CHECK(std::none_of(cues.begin(), cues.end(),
                       [](const auto& cue) { return cue.loudness > 0.0f; }));
}

TEST_CASE("A cue follows yaw, uses mixer gain and clears when playback stops", "[audio][cues]") {
    const std::array sources{PlayingSound{{4, 0, 0}, 0.4f, SoundKind::Footstep, 4.0f},
                             PlayingSound{{2, 0, 0}, 0.2f, SoundKind::Footstep, 4.0f},
                             PlayingSound{{4, 0, 0}, 0.9f, SoundKind::Gunfire, 60.0f}};
    const float right = std::numbers::pi_v<float> * 0.5f;
    auto cues = game::sound_cues(sources, {}, 0.0f);
    CHECK(cues[6].bearing == Catch::Approx(right));
    CHECK(cues[6].loudness == 0.4f);
    CHECK(cues[game::kCueSectors + 6].loudness == 0.9f);
    cues = game::sound_cues(sources, {}, right);
    CHECK(cues[0].loudness == 0.4f);
    CHECK(game::sound_cues({}, {}, right)[0].loudness == 0.0f);
}

TEST_CASE("Surface changes the sample but never extends hearing range", "[audio][footsteps]") {
    game::FootstepEvent event;
    event.stepped = true;
    event.variant = 2;
    event.gain = 0.45f;
    const auto clip = game::footfall_clip(game::FootfallBank::Metal, event);
    CHECK(std::string_view(clip.file) == "step_metal3.wav");
    CHECK(clip.gain == event.gain);
    CHECK(game::footfall_range(event, {6, 0, 0}, true, false) == Catch::Approx(10.0f));
    CHECK(game::footfall_range(event, {6, 0, 0}, false, true) == game::kLightStepRange);
    event.stepped = false;
    event.landed = true;
    event.land_gain = 1.0f;
    CHECK(std::string_view(game::footfall_clip(game::FootfallBank::Wood, event).file) ==
          "land_wood.wav");
    CHECK(game::footfall_range(event, {}, false, false) == 60.0f);
    CHECK(game::footfall_range(event, {}, false, true) == game::kLightStepRange);
    CHECK(game::landing_hearing_range(0.0f) == 0.0f);
}

TEST_CASE("Zombie cues have a separate track at the same bearing as steps and shots",
          "[audio][cues][zombies]") {
    const std::array sources{PlayingSound{{0, 0, -2}, 0.2f, SoundKind::Footstep, 4.0f},
                             PlayingSound{{0, 0, -2}, 0.3f, SoundKind::Gunfire, 60.0f},
                             PlayingSound{{0, 0, -3}, 0.5f, SoundKind::Zombie, 4.0f},
                             PlayingSound{{0, 0, -7}, 1.0f, SoundKind::Zombie, 4.0f}};
    const auto cues = game::sound_cues(sources, {}, 0.0f);
    CHECK(cues[0].loudness == 0.2f);
    CHECK(cues[game::kCueSectors].loudness == 0.3f);
    CHECK(cues[2 * game::kCueSectors].kind == SoundKind::Zombie);
    CHECK(cues[2 * game::kCueSectors].loudness == 0.5f);
}

TEST_CASE("The four nearest audible zombie events win regardless of serial or volume",
          "[audio][zombies]") {
    game::ZombieTracks tracks;
    std::array<game::ZombieView, game::kMaxZombieViews> crowd{};
    for (std::size_t i = 0; i < crowd.size(); ++i) {
        crowd[i].serial = static_cast<std::uint16_t>(i + 1);
        crowd[i].position[0] = static_cast<std::int16_t>((crowd.size() - i) * 64);
        crowd[i].state = game::ZombieState::WindUp;
    }
    tracks.push(1, crowd);
    auto events = tracks.take_sounds();
    REQUIRE(events.size() == crowd.size());
    events.push_back({"muted", {1, 0, 0}, 1.0f, 1.0f, 0.5f});
    game::nearest_zombie_sounds(events, {});
    REQUIRE(events.size() == 4);
    for (const auto& event : events) {
        CHECK(event.position.x <= 4.0f);
        CHECK(std::string_view(event.file) == "zombie_swing.wav");
    }
    // The next audio frame also considers still-playing sounds.
    eng::NearestSounds<int> playing;
    for (int i = 1; i <= 4; ++i)
        playing.consider(i, {0, 0, static_cast<float>(i)}, 4.0f);
    playing.consider(5, {4, 0, 0}, 10.0f);
    CHECK(playing.contains(4));
    CHECK_FALSE(playing.contains(5));
    playing.consider(6, {1, 1, 0}, 10.0f);
    CHECK_FALSE(playing.contains(4));
    CHECK(playing.contains(6));
    CHECK(playing.contains(1));
}

TEST_CASE("Zombie state and hit edges sound once even across duplicate packets",
          "[audio][zombies]") {
    game::ZombieTracks tracks;
    game::ZombieView body;
    body.serial = 7;
    auto edge = [&](std::uint32_t tick, game::ZombieState state, bool flash,
                    std::string_view file) {
        body.state = state;
        body.flash = flash;
        tracks.push(tick, std::array{body});
        tracks.push(tick, std::array{body});
        const auto sounds = tracks.take_sounds();
        REQUIRE(sounds.size() == 1);
        CHECK(std::string_view(sounds.front().file) == file);
        CHECK(tracks.take_sounds().empty());
    };
    edge(1, game::ZombieState::Rising, false, "zombie_rise.wav");
    body.state = game::ZombieState::Chasing;
    tracks.push(61, std::array{body});
    edge(301, game::ZombieState::Chasing, false, "zombie_groan.wav");
    edge(304, game::ZombieState::Chasing, true, "zombie_hurt.wav");
    tracks.push(307, std::array{body});
    CHECK(tracks.take_sounds().empty());
    edge(310, game::ZombieState::WindUp, false, "zombie_swing.wav");
    edge(346, game::ZombieState::Recover, false, "zombie_swipe.wav");
    edge(349, game::ZombieState::Dying, true, "zombie_fall.wav");
    tracks.push(352, std::array{body});
    CHECK(tracks.take_sounds().empty());
}

TEST_CASE("Only board losses and round boundaries trigger ambience", "[audio][zombies]") {
    game::ZombieAmbience ambience;
    game::ZombieEconomy economy;
    economy.boards[0] = 3;
    const std::array windows{game::ZombieWindow{{2, 0, 4}, {0, 0, 1}, 0}};
    std::vector<game::ZombieSound> events;
    auto update = [&](std::uint16_t round, bool cleared) {
        events.clear();
        const auto* cue = ambience.update(round, cleared, economy, windows, events);
        return std::string_view(cue ? cue : "");
    };
    CHECK(update(4, false).empty());
    CHECK(events.empty());
    economy.boards[0] = 1;
    CHECK(update(4, false).empty());
    REQUIRE(events.size() == 1);
    CHECK(std::string_view(events.front().file) == "zombie_board.wav");
    CHECK(events.front().position == glm::vec3(2, 1, 4));
    economy.boards[0] = 2;
    CHECK(update(4, true) == "zombie_clear.wav");
    CHECK(events.empty());
    CHECK(update(4, true).empty());
    CHECK(update(5, false) == "zombie_round.wav");
    CHECK(update(5, false).empty());
}

TEST_CASE("Arc damage, recharge and dispatch cues fire once across dropped and repeated frames",
          "[zombies][audio][traps][exfil]") {
    game::ZombieAmbience ambience;
    game::ZombieEconomy economy;
    economy.power = true;
    const std::array traps{game::ZombieTrap{{0, 1, 0}, {6, 3, 4}, {4, 1, 0}}};
    std::vector<game::ZombieSound> events;
    const auto update = [&] {
        events.clear();
        const auto* cue = ambience.update(15, false, economy, {}, events, traps);
        return std::string_view(cue ? cue : "");
    };
    CHECK(update().empty());
    CHECK(events.empty());
    economy.traps[0].active_ticks = 359;
    update();
    REQUIRE(events.size() == 1);
    CHECK(std::string_view(events.front().file) == "zombie_trap.wav");
    CHECK(events.front().position == traps[0].center);
    update();
    CHECK(events.empty());
    economy.traps[0].active_ticks = 303;
    update();
    CHECK(events.size() == 1);
    economy.traps[0].active_ticks = 0;
    economy.traps[0].cooldown_ticks = 2;
    update();
    CHECK(events.empty());
    economy.traps[0].cooldown_ticks = 0;
    economy.exfil_ticks = game::kZombieExfilTicks;
    CHECK(update() == "zombie_beacon.wav");
    REQUIRE(events.size() == 1);
    CHECK(std::string_view(events.front().file) == "zombie_ready.wav");
    CHECK(events.front().position == traps[0].lever);
    CHECK(update().empty());
    CHECK(events.empty());
}

TEST_CASE("Replay audio ignores frozen ticks and recognises reused zombie slots",
          "[audio][zombies][replay]") {
    game::ReplayZombieAudio replay;
    std::array<std::optional<game::Zombie>, 1> horde{};
    auto& body = horde.front().emplace();
    body.serial = 1;
    body.state = game::ZombieState::Chasing;
    CHECK(replay.sample(horde, 1).empty());
    body.state = game::ZombieState::WindUp;
    auto events = replay.sample(horde, 2);
    REQUIRE(events.size() == 1);
    CHECK(std::string_view(events.front().file) == "zombie_swing.wav");
    CHECK(replay.sample(horde, 2).empty());
    body.serial = 2;
    body.kind = game::ZombieKind::Brute;
    events = replay.sample(horde, 3);
    REQUIRE(events.size() == 1);
    CHECK(std::string_view(events.front().file) == "zombie_brute.wav");
}
}  // namespace
