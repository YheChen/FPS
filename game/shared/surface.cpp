#include "game/shared/surface.h"

#include "engine/assets/surface.h"
#include "engine/physics/character_controller.h"
#include "engine/physics/physics_world.h"

namespace game {

FootfallBank surface_underfoot(const eng::PhysicsWorld& world, glm::vec3 feet) {
    // Interpolated feet can straddle the lip of a ramp. Probe one walkable
    // step either side of them without picking up a floor far below a ledge.
    constexpr float step = eng::CharacterConfig{}.step_height;
    constexpr glm::vec3 down{0.0f, -1.0f, 0.0f};
    const auto hit = world.raycast(feet - down * step, down, 2.0f * step);
    if (!hit)
        return FootfallBank::Concrete;

    // Collision tags include more surfaces than there are sample banks.
    switch (static_cast<eng::Surface>(hit->tread != 0 ? hit->tread : hit->material)) {
        case eng::Surface::Metal:
            return FootfallBank::Metal;
        case eng::Surface::Wood:
            return FootfallBank::Wood;
        case eng::Surface::Concrete:
        case eng::Surface::Brick:
        case eng::Surface::Dirt:
        case eng::Surface::Glass:
        case eng::Surface::Default:
            return FootfallBank::Concrete;
    }
    return FootfallBank::Concrete;
}

}  // namespace game
