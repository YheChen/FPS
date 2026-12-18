#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <random>
#include <span>
#include <vector>

#include <glm/glm.hpp>

#include "engine/physics/physics_world.h"
#include "engine/rendering/gpu_mesh.h"
#include "engine/rendering/shader.h"
#include "engine/rendering/texture.h"
#include "game/shared/break_collision.h"
#include "game/shared/breakables.h"

namespace game {

// The same bit removes the collision, opaque geometry and translucent pane.
// Only an observed intact -> broken edge produces debris and positional audio.
class BreakEffects {
public:
    BreakEffects();
    bool ready() const { return glass_.has_value(); }
    void install(eng::PhysicsWorld& world, std::span<const Breakable> pieces);
    std::vector<Breakable> apply(eng::PhysicsWorld& world, std::uint64_t broken, bool silent);

    enum class Mesh { Frame, Crate, Fragment };
    struct Object {
        Mesh mesh;
        glm::mat4 model;
        glm::vec3 tint;
    };
    std::span<const Object> opaque(float dt);
    void draw_crate(const eng::GpuMesh& cube, const eng::Texture2D& white) const;
    void draw_fragment() const { fragment_->draw(); }
    int draw_glass(const eng::GpuMesh& cube, const glm::mat4& vp, glm::vec3 eye);

private:
    void rebuild();
    void burst(const Breakable& piece);
    struct Fragment {
        glm::vec3 position, velocity, axis, size, tint;
        float angle, spin, lifetime;
    };
    std::optional<eng::Shader> glass_;
    std::optional<eng::Texture2D> crate_;
    std::optional<eng::GpuMesh> fragment_;
    BreakCollision collision_;
    std::vector<Breakable> pieces_, panes_;
    std::uint64_t broken_ = 0;
    std::vector<Object> objects_;
    std::size_t fixed_count_ = 0;
    std::vector<Fragment> fragments_;
    std::minstd_rand random_{719};
};

}  // namespace game
