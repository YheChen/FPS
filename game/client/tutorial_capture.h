#pragma once

#if !defined(__EMSCRIPTEN__)
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <system_error>

#include <glm/glm.hpp>

#include "engine/core/log.h"
#include "engine/rendering/screenshot.h"
#include "game/client/tutorial.h"
#include "game/shared/input_command.h"
#include "game/shared/player_movement.h"
#include "game/shared/weapon.h"

namespace game {

// Screenshot verification drives normal practice commands. It cannot set a
// lesson, award a hit or move the player outside the movement simulation.
struct TutorialCapture {
    std::optional<Lesson> current;
    int ticks = 0;
    bool captured = false;
    bool captured_plant = false;

    void drive(Lesson lesson, const PlayerState& player, InputCommand& command) {
        if (lesson != current) {
            current = lesson;
            captured = false;
            ticks = 0;
            eng::log::info("Tutorial step {} at ({:.2f},{:.2f},{:.2f})",
                           static_cast<int>(lesson) + 1, player.position.x, player.position.y,
                           player.position.z);
        }
        ++ticks;
        command.buttons = 0;
        command.yaw = kTutorialYaw;
        command.pitch = -0.12f;
        if (lesson == Lesson::Look)
            command.pitch = 0;
        const auto face = [&](const glm::vec3& goal) {
            const auto delta = goal - player.position - glm::vec3{0, eye_height_for(player), 0};
            command.yaw = std::atan2(delta.x, -delta.z);
            command.pitch = std::atan2(delta.y, std::hypot(delta.x, delta.z));
        };
        if (lesson >= Lesson::Shoot && lesson <= Lesson::Frag)
            face(kTutorialTarget);
        if (lesson == Lesson::Plant)
            face(kTutorialSite + glm::vec3{0, 1, 0});
        if (!captured)
            return;
        const auto press = [&](Button key) { set_button(command, key, true); };
        switch (lesson) {
            case Lesson::Look:
                command.yaw += 0.25f;
                break;
            case Lesson::Move:
                press(Button::Forward);
                break;
            case Lesson::Sprint:
                press(Button::Forward);
                press(Button::Sprint);
                break;
            case Lesson::Jump:
                press(Button::Forward);
                if (player.on_ground)
                    press(Button::Jump);
                break;
            case Lesson::Crouch:
                if (player.on_ground)
                    press(Button::Crouch);
                break;
            case Lesson::Slide:
                press(Button::Forward);
                press(Button::Sprint);
                if (player.sprinting && player.velocity.z > 6.3f)
                    press(Button::Crouch);
                break;
            case Lesson::Mantle:
                press(Button::Forward);
                if (player.position.z > 11.65f && !player.crouching && !player.tech.slide_ticks)
                    press(Button::Jump);
                break;
            case Lesson::Shoot:
                if (player.on_ground && !player.tech.mantle_ticks)
                    press(Button::Fire);
                break;
            case Lesson::Reload:
                press(Button::Reload);
                break;
            case Lesson::Aim:
                press(Button::Aim);
                break;
            case Lesson::Switch:
                command.weapon_slot = kPistolSlot;
                break;
            case Lesson::Frag:
                if (ticks < 18)
                    press(Button::Grenade);
                break;
            case Lesson::Plant:
                if (!at_tutorial_site(player.position))
                    press(Button::Forward);
                else
                    press(Button::Use);
                break;
            case Lesson::Complete:
                break;
        }
    }

    void save(const std::string& directory, const Tutorial& tutorial, int width, int height) {
        const auto lesson = tutorial.lesson;
        if (!captured_plant && plant_progress(tutorial) >= 0.5f && lesson == Lesson::Plant)
            captured_plant = eng::save_framebuffer_png(
                std::filesystem::path(directory) / "13b-hold.png", width, height);
        constexpr std::array names{"01-look",   "02-move",   "03-sprint", "04-jump",    "05-crouch",
                                   "06-slide",  "07-mantle", "08-shoot",  "09-reload",  "10-aim",
                                   "11-switch", "12-frag",   "13-plant",  "14-complete"};
        if (lesson == Lesson::Complete && lesson != current) {
            current = lesson;
            captured = false;
        }
        if (current != lesson || captured || (lesson != Lesson::Complete && ticks < 24) ||
            width < 1 || height < 1)
            return;
        std::error_code ec;
        std::filesystem::create_directories(directory, ec);
        const auto file = std::filesystem::path(directory) /
                          (std::string(names[static_cast<std::size_t>(lesson)]) + ".png");
        captured = !ec && eng::save_framebuffer_png(file, width, height);
        ticks = 0;
    }
};
}  // namespace game
#endif
