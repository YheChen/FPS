#include "game/client/tutorial.h"

#include <cmath>

#include "game/shared/weapon.h"

namespace game {
namespace {

bool moving(const InputCommand& command) {
    return has_button(command, Button::Forward) || has_button(command, Button::Back) ||
           has_button(command, Button::Left) || has_button(command, Button::Right);
}

bool planting(const TutorialTick& tick) {
    // Match Search's hold_inputs. Even pressing into a wall or coasting
    // after letting go of the stick interrupts a plant.
    const auto& player = tick.after;
    return has_button(tick.command, Button::Use) && at_tutorial_site(player.position) &&
           player.on_ground && !moving(tick.command) && !has_button(tick.command, Button::Jump) &&
           glm::length(glm::vec2{player.velocity.x, player.velocity.z}) <= 0.1f;
}

}  // namespace

bool at_tutorial_site(const glm::vec3& feet) {
    return glm::distance(feet, kTutorialSite) <= kTutorialRadius;
}

float plant_progress(const Tutorial& tutorial) {
    return static_cast<float>(tutorial.plant_ticks) / kTutorialPlantTicks;
}

void advance_tutorial(Tutorial& tutorial, const TutorialTick& tick) {
    if (tutorial.lesson == Lesson::Complete)
        return;
    if (tick.skip) {
        tutorial = {.lesson = Lesson::Complete, .skipped = true};
        return;
    }

    const auto& command = tick.command;
    const auto& before = tick.before;
    const auto& after = tick.after;
    switch (tutorial.lesson) {
        case Lesson::Look:
            // Angle from the initial horizontal view, including across the yaw seam.
            if (std::cos(command.yaw - kTutorialYaw) * std::cos(command.pitch) <=
                std::cos(glm::radians(5.0f)))
                tutorial.lesson = Lesson::Move;
            break;
        case Lesson::Move:
            if (moving(command) &&
                (before.position.x != after.position.x || before.position.z != after.position.z))
                tutorial.lesson = Lesson::Sprint;
            break;
        case Lesson::Sprint:
            if (after.sprinting)
                tutorial.lesson = Lesson::Jump;
            break;
        case Lesson::Jump:
            if (has_button(command, Button::Jump) && before.on_ground && !after.on_ground &&
                after.velocity.y > 0.0f)
                tutorial.lesson = Lesson::Crouch;
            break;
        case Lesson::Crouch:
            if (has_button(command, Button::Crouch) && after.crouching && !after.tech.slide_ticks)
                tutorial.lesson = Lesson::Slide;
            break;
        case Lesson::Slide:
            if (after.tech.slide_ticks > before.tech.slide_ticks)
                tutorial.lesson = Lesson::Mantle;
            break;
        case Lesson::Mantle:
            if (after.tech.mantle_ticks > before.tech.mantle_ticks)
                tutorial.lesson = Lesson::Shoot;
            break;
        case Lesson::Shoot:
            if (tick.target_hit)
                tutorial.lesson = Lesson::Reload;
            break;
        case Lesson::Reload:
            // An empty magazine can start a reload without the player asking.
            if (has_button(command, Button::Reload) && tick.reload_started)
                tutorial.lesson = Lesson::Aim;
            break;
        case Lesson::Aim:
            if (wants_ads(command, after.sprinting) && tick.ads_fraction >= 1.0f)
                tutorial.lesson = Lesson::Switch;
            break;
        case Lesson::Switch:
            if (tick.switched)
                tutorial.lesson = Lesson::Frag;
            break;
        case Lesson::Frag:
            if (tick.frag_thrown)
                tutorial.lesson = Lesson::Plant;
            break;
        case Lesson::Plant:
            tutorial.plant_ticks = planting(tick) ? tutorial.plant_ticks + 1 : 0;
            if (tutorial.plant_ticks == kTutorialPlantTicks)
                tutorial.lesson = Lesson::Complete;
            break;
        case Lesson::Complete:
            break;
    }
}

}  // namespace game
