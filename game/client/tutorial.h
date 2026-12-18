#pragma once

#include <numbers>

#include <glm/glm.hpp>

#include "game/shared/input_command.h"
#include "game/shared/player_movement.h"

namespace game {

// Face arena01's south cover, with a practice dummy beyond it and site B
// to the side. The HUD and the checks use the same landmarks.
inline constexpr float kTutorialYaw = std::numbers::pi_v<float>;
inline constexpr glm::vec3 kTutorialLedge{0, 1.2f, 13};
inline constexpr glm::vec3 kTutorialTarget{0, 1, 17};
inline constexpr glm::vec3 kTutorialSite{10, 0, 10};
inline constexpr float kTutorialRadius = 3.0f;
inline constexpr int kTutorialPlantTicks = 3 * 60;

enum class Lesson {
    Look,
    Move,
    Sprint,
    Jump,
    Crouch,
    Slide,
    Mantle,
    Shoot,
    Reload,
    Aim,
    Switch,
    Frag,
    Plant,
    Complete
};

struct Tutorial {
    Lesson lesson = Lesson::Look;
    int plant_ticks = 0;
    bool skipped = false;
};

// Sample once per simulation tick, after movement and weapon resolution.
// Events are local to this tick, so an early action cannot finish a later lesson.
struct TutorialTick {
    InputCommand command{.yaw = kTutorialYaw};
    PlayerState before{};
    PlayerState after{};
    bool target_hit = false;
    bool reload_started = false;
    float ads_fraction = 0.0f;
    bool switched = false;
    bool frag_thrown = false;
    bool skip = false;
};

void advance_tutorial(Tutorial& tutorial, const TutorialTick& tick);
bool at_tutorial_site(const glm::vec3& feet);
float plant_progress(const Tutorial& tutorial);

}  // namespace game
