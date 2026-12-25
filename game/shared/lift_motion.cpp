#include "game/shared/lift_motion.h"

#include <cmath>
#include <cstddef>
#include <cstdint>

#include "engine/assets/surface.h"

namespace game {

void install_lifts(eng::PhysicsWorld& world, const Traversal& traversal) {
    sync_lifts(world, traversal, 0);
}

void sync_lifts(eng::PhysicsWorld& world, const Traversal& traversal, std::uint32_t tick) {
    for (std::size_t i = 0; i < traversal.lifts.size(); ++i) {
        const Lift& lift = traversal.lifts[i];
        world.set_platform(i, lift_position(lift, tick), lift.size * 0.5f,
                           static_cast<std::uint32_t>(eng::Surface::Metal));
    }
}

glm::vec3 lift_displacement(const Traversal& traversal, std::uint32_t tick, glm::vec3 feet) {
    if (tick == 0)
        return {};
    for (const Lift& lift : traversal.lifts) {
        const glm::vec3 previous = lift_position(lift, tick - 1);
        const glm::vec3 offset = feet - previous;
        const glm::vec3 half = lift.size * 0.5f;
        if (std::abs(offset.x) <= half.x && std::abs(offset.z) <= half.z &&
            std::abs(offset.y - half.y) <= 0.04f) {
            return lift_position(lift, tick) - previous;
        }
    }
    return {};
}

}  // namespace game
