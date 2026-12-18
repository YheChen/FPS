#include "game/client/sound_cues.h"

#include <algorithm>
#include <array>
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <numbers>
#include <string_view>

#include "game/client/footfall_audio.h"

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
}  // namespace
