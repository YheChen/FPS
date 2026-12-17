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
#include "engine/rendering/mesh_data.h"
#include "engine/rendering/shader.h"
#include "engine/rendering/texture.h"
#include "game/shared/break_collision.h"
#include "game/shared/breakables.h"

namespace game {

eng::Texture2D crate_texture();
eng::MeshData fragment_mesh();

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
    int draw_glass(const eng::GpuMesh& cube, const glm::mat4& vp, glm::vec3 eye);

private:
    void rebuild();
    void burst(const Breakable& piece);
    struct Fragment {
        glm::vec3 position, velocity, axis, size, tint;
        float angle, spin, lifetime;
    };
    std::optional<eng::Shader> glass_;
    BreakCollision collision_;
    std::vector<Breakable> pieces_, panes_;
    std::uint64_t broken_ = 0;
    std::vector<Object> objects_;
    std::size_t fixed_count_ = 0;
    std::vector<Fragment> fragments_;
    std::minstd_rand random_{719};
};

}  // namespace game
