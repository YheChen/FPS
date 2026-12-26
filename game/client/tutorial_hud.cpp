#include "game/client/tutorial_hud.h"

#include <imgui.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <format>
#include <string>
#include <string_view>

#include "game/client/hotbar.h"
#include "game/client/hud_bindings.h"
#include "game/client/match_hud.h"
#include "game/client/ping.h"
#include "game/client/touch.h"
#include "game/client/ui.h"
#include "game/client/weapon_controls.h"

namespace game {
namespace {

struct Prompt {
    std::string text;
    TouchButton highlight = TouchButton::Count;
};

Prompt instruction(Lesson lesson, const Settings& settings, const PlayerState& player,
                   const Loadout& loadout, const Arsenal& arsenal, bool touch, bool controller) {
    const HudBindings hints{settings, touch, controller};
    const auto button = [&](Action action, PadAction pad, std::string_view name) {
        if (touch)
            return std::string(name);
        return std::format("[{}]", hints.control(action, pad, name));
    };
    const auto& weapon = loadout.weapons[loadout.slot];
    switch (lesson) {
        case Lesson::Look:
            if (touch)
                return {"Drag on the right to look around"};
            if (controller)
                return {settings.pad_swap_sticks ? "Tilt the left stick to look around"
                                                 : "Tilt the right stick to look around"};
            return {"Move the mouse to look around"};
        case Lesson::Move:
            if (touch)
                return {"Drag on the left to move"};
            if (controller)
                return {settings.pad_swap_sticks ? "Tilt the right stick to move"
                                                 : "Tilt the left stick to move"};
            return {std::format("Use [{}] [{}] [{}] [{}] to move", hints.key(Action::Forward),
                                hints.key(Action::Left), hints.key(Action::Back),
                                hints.key(Action::Right))};
        case Lesson::Sprint: {
            if (touch)
                return {"Push the left stick all the way up to sprint"};
            if (settings.auto_sprint) {
                if (controller)
                    return {"Push the movement stick forward to auto sprint"};
                return {
                    std::format("Hold [{}] to sprint automatically", hints.key(Action::Forward))};
            }
            const auto sprint = button(Action::Sprint, PadAction::Sprint, "");
            if (controller)
                return {std::format("Move forward and hold {} to sprint", sprint)};
            return {std::format("Hold [{}] + {} to sprint forward", hints.key(Action::Forward),
                                sprint)};
        }
        case Lesson::Jump:
            return {std::format("Tap {} to jump",
                                button(Action::Jump, PadAction::Jump, "the up arrow")),
                    TouchButton::Jump};
        case Lesson::Crouch:
            return {std::format("{} {} to crouch", settings.toggle_crouch ? "Tap" : "Hold",
                                button(Action::Crouch, PadAction::Crouch, "the down arrow")),
                    TouchButton::Crouch};
        case Lesson::Slide:
            if (settings.toggle_crouch && player.crouching)
                return {std::format("Tap {} again to stand before sprinting",
                                    button(Action::Crouch, PadAction::Crouch, "Crouch")),
                        TouchButton::Crouch};
            // New players often reach the wall before they try this. A slide needs
            // a run-up even with the sprint button already held.
            if ((player.sprinting || glm::distance(player.position, kTutorialLedge) < 3.0f) &&
                std::hypot(player.velocity.x, player.velocity.z) < 0.5f)
                return {"Back up to make room for a running slide"};
            return {std::format("Sprint forward, then {} {} to slide",
                                settings.toggle_crouch ? "tap" : "hold",
                                button(Action::Crouch, PadAction::Crouch, "Crouch")),
                    TouchButton::Crouch};
        case Lesson::Mantle:
            if (player.crouching)
                return {std::format("{} {} to stand before climbing",
                                    settings.toggle_crouch ? "Tap" : "Release",
                                    button(Action::Crouch, PadAction::Crouch, "Crouch")),
                        TouchButton::Crouch};
            return {std::format("Walk to the blue ledge and tap {} to mantle",
                                button(Action::Jump, PadAction::Jump, "Jump")),
                    TouchButton::Jump};
        case Lesson::Shoot:
            return {std::format("Aim at the target and press {} to shoot",
                                button(Action::Fire, PadAction::Fire, "Fire")),
                    TouchButton::Fire};
        case Lesson::Reload:
            if (weapon.reloading())
                return {"Wait for the automatic reload to finish"};
            if (weapon.ammo == arsenal.at(loadout.slot).magazine_size)
                return {std::format("Full magazine. Press {} to fire a shot",
                                    button(Action::Fire, PadAction::Fire, "Fire")),
                        TouchButton::Fire};
            return {std::format("Tap {} to reload",
                                button(Action::Reload, PadAction::Interact, "the curved arrow")),
                    TouchButton::Reload};
        case Lesson::Aim:
            if (player.sprinting)
                return {"Stop sprinting to aim down sights"};
            return {std::format("{} {} to aim down sights", settings.toggle_aim ? "Tap" : "Hold",
                                button(Action::Aim, PadAction::Aim, "the crosshair")),
                    TouchButton::Aim};
        case Lesson::Switch: {
            const Hotbar hotbar{loadout.owned};
            const auto next = hotbar.index(hotbar.cycle(loadout.slot, 1));
            if (!next)
                return {};
            const auto cycle = button(kWeaponActions[*next], PadAction::Cycle, "the double arrows");
            return {std::format("Tap {}{} to switch weapons", cycle,
                                touch || controller ? "" : " or scroll"),
                    TouchButton::Cycle};
        }
        case Lesson::Frag:
            return {std::format("Press and release {} to throw a frag",
                                button(Action::Grenade, PadAction::Grenade, "the grenade")),
                    TouchButton::Grenade};
        case Lesson::Plant:
            if (!at_tutorial_site(player.position))
                return {"Move to site B to plant the bomb"};
            return {std::format("Stand still and hold {} for 3s to plant",
                                button(Action::Use, PadAction::Interact, "USE")),
                    TouchButton::Use};
        case Lesson::Complete:
            break;
    }
    return {};
}

void guide(const eng::Camera& camera, glm::vec3 goal, std::string_view name, float s) {
    const auto screen = ImGui::GetIO().DisplaySize;
    const auto clip = camera.view_projection() * glm::vec4(goal, 1.0f);
    const auto arrow = ping_arrow(clip, {screen.x, screen.y}, 0);
    if (!arrow) {
        const auto label = std::format("{}   {:.0f}m", name, glm::distance(camera.position, goal));
        draw_world_label(camera, goal, label, {1.0f, 0.81f, 0.27f});
        return;
    }

    // Point just outside the reticle, clear of the touch controls. When the
    // goal is behind us, guide the player to turn instead of looking down.
    const auto delta = goal - camera.position;
    const bool behind = glm::dot(glm::vec3{delta.x, 0, delta.z}, camera.forward()) < 0;
    const auto dir = behind ? glm::vec2{clip.x < 0 ? -1.0f : 1.0f, 0} : arrow->direction;
    const glm::vec2 center{screen.x * 0.5f, screen.y * 0.5f};
    const glm::vec2 side{-dir.y, dir.x};
    const auto at = [&](float along, float across) {
        const auto point = center + (dir * along + side * across) * s;
        return ImVec2{point.x, point.y};
    };
    auto* draw = ImGui::GetBackgroundDrawList();
    draw->AddTriangleFilled(at(84, 0), at(62, 14), at(62, -14), ui::ink);
    draw->AddTriangleFilled(at(80, 0), at(64, 10), at(64, -10), ui::accent);
}

}  // namespace

void draw_tutorial(const Tutorial& tutorial, const eng::Camera& camera, const Settings& settings,
                   const PlayerState& player, const Loadout& loadout, const Arsenal& arsenal,
                   bool touch, bool controller) {
    const auto screen = ImGui::GetIO().DisplaySize;
    // On phones the first row of controls starts just below 15% of screen height.
    const float s = std::min({ui::scale(), screen.x / 460, screen.y / 540});
    if (s <= 0.0f || tutorial.lesson == Lesson::Complete)
        return;

    const auto prompt =
        instruction(tutorial.lesson, settings, player, loadout, arsenal, touch, controller);
    auto* draw = ImGui::GetBackgroundDrawList();
    const auto at = [&](float x, float y) { return ImVec2{screen.x * 0.5f + x * s, (10 + y) * s}; };
    draw->AddRectFilled(at(-218, 0), at(218, 68), ui::panel);
    draw->AddRectFilled(at(-218, 0), at(-214, 68), ui::accent);
    constexpr int count = static_cast<int>(Lesson::Complete);
    const int step = static_cast<int>(tutorial.lesson);
    ui::text(draw, at(-200, 17), 17 * s, ui::accent,
             std::format("TUTORIAL    {:02} / {}", step + 1, count), {0, 0.5f}, true);
    constexpr float segment = 174.0f / count;
    for (int i = 0; i < count; ++i) {
        const float left = -80 + static_cast<float>(i) * segment;
        draw->AddRectFilled(at(left, 15), at(left + segment - 2, 19),
                            i < step    ? ui::accent
                            : i == step ? ui::white
                                        : ui::line);
    }
    const auto skip = std::format("[{}]   SKIP", HudBindings{settings, touch, controller}.menu());
    const float skip_size =
        16 * s * std::min(1.0f, 100 * s / std::max(1.0f, ui::measure(16 * s, skip, true).x));
    ui::text(draw, at(202, 17), skip_size, ui::muted, skip, {1, 0.5f}, true);

    // A remap can replace a one-letter key with a name like "Caps Lock".
    const float width = ui::measure(25 * s, prompt.text, true).x;
    const float fit = std::min(1.0f, 400 * s / std::max(width, 1.0f));
    ui::text(draw, at(0, 45), 25 * s * fit, ui::white, prompt.text, {0.5f, 0.5f}, true);
    if (touch && prompt.highlight != TouchButton::Count) {
        const auto layout = touch_layout({screen.x, screen.y});
        const auto& hit = layout.buttons[static_cast<std::size_t>(prompt.highlight)];
        draw->AddCircle({hit.center.x, hit.center.y}, hit.radius + 3 * s, ui::accent, 0, 3 * s);
    }

    if (tutorial.lesson == Lesson::Mantle) {
        // Mark the front of the cover, away from the dummy just beyond its lip.
        const float drop = std::min(0.6f, glm::distance(camera.position, kTutorialLedge) * 0.06f);
        guide(camera, kTutorialLedge - glm::vec3{0, drop, 0}, "LEDGE", s);
    } else if (tutorial.lesson == Lesson::Shoot) {
        guide(camera, kTutorialTarget + glm::vec3{0, 1, 0}, "TARGET", s);
    } else if (tutorial.lesson == Lesson::Plant) {
        if (at_tutorial_site(player.position)) {
            draw->AddRectFilled(at(-214, 63), at(218, 68), ui::line);
            draw->AddRectFilled(at(-214, 63), at(-214 + 432 * plant_progress(tutorial), 68),
                                ui::accent);
        } else {
            guide(camera, kTutorialSite + glm::vec3{0, 1, 0}, "SITE B", s);
        }
    }
}

}  // namespace game
