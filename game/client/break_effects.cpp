#include "game/client/break_effects.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <random>
#include <span>
#include <string_view>
#include <vector>

#include <glm/gtc/matrix_transform.hpp>

#include "engine/rendering/gl.h"
#include "engine/rendering/mesh_data.h"

namespace game {
namespace {
// Reflected sky, grazing-angle tint and two glints that slide across the
// pane as the camera moves. The frame is opaque and casts a normal shadow.
constexpr std::string_view vertex = R"(
layout(location = 0) in vec3 position;
layout(location = 1) in vec3 normal;
layout(location = 2) in vec2 uv;
uniform mat4 vp;
uniform vec3 center;
uniform vec3 size;
out vec3 world;
out vec3 n;
out vec2 st;
void main() {
    world = center + size * position;
    n = normal;
    st = uv;
    gl_Position = vp * vec4(world, 1.0);
}
)";
constexpr std::string_view fragment = R"(
in vec3 world;
in vec3 n;
in vec2 st;
uniform vec3 eye;
out vec4 color;
void main() {
    vec3 view = normalize(eye - world);
    float fresnel = pow(1.0 - clamp(dot(view, n), 0.0, 1.0), 3.0);
    vec2 edge = min(st, 1.0 - st);
    float rim = 1.0 - smoothstep(0.02, 0.055, min(edge.x, edge.y));
    float x = st.x - 0.42 * st.y + dot(view.xz, vec2(n.z,-n.x)) * 0.17;
    float shine = 1.0 - smoothstep(0.018, 0.043, abs(x - 0.23));
    shine += 1.0 - smoothstep(0.003, 0.012, abs(x - 0.30));
    vec3 sky = mix(vec3(0.02,0.22,0.32), vec3(0.48,0.85,1.0), st.y);
    color = vec4(sky + 0.35 * shine + 0.23 * rim, 0.23 + 0.36*fresnel + 0.15*rim + 0.20*shine);
}
)";

glm::mat4 box(glm::vec3 center, glm::vec3 size) {
    return glm::scale(glm::translate(glm::mat4{1}, center), size);
}

// One mipmapped face shared by every crate. Draw the grain along each
// board and its braces, with recessed seams and paired iron fasteners.
eng::Texture2D crate_texture() {
    constexpr int side = 256;
    std::vector<std::uint8_t> pixels;
    pixels.reserve(side * side * 4);
    std::minstd_rand rng{554};
    for (int y = 0; y < side; ++y) {
        for (int x = 0; x < side; ++x) {
            const int u = std::min(x, side - 1 - x);
            const int v = std::min(y, side - 1 - y);
            const int edge = std::min(u, v);
            const int cross = std::abs(u - v);
            const bool rail = edge < 25;
            const bool brace = !rail && cross < 18;
            const int across = rail ? edge : brace ? cross : x;
            const int along = rail && v < u ? x : y;
            const float grain = std::sin(static_cast<float>(across) * 2.4f +
                                         1.8f * std::sin(static_cast<float>(along) * 0.044f));
            float shade = (rail || brace ? 196.0f : 141.0f) + 8.0f * grain +
                          static_cast<float>(rng() % 17) - 8.0f;
            if (edge < 2 || edge == 24 || (!rail && !brace && x % 42 < 2))
                shade *= 0.41f;
            else if (!rail && (edge < 30 || (!brace && cross < 24)))
                shade *= 0.66f;
            else if (edge == 3 || edge == 23 || (brace && cross >= 16))
                shade *= 1.14f;
            const int nail = (u - 13) * (u - 13) + (v - 13) * (v - 13);
            glm::vec3 rgb = shade * glm::vec3{1.0f, 0.69f, 0.39f};
            if (nail < 26)
                rgb = glm::vec3{nail > 13 ? 33.0f : v > 13 ? 134.0f : 75.0f};
            for (int channel = 0; channel < 3; ++channel)
                pixels.push_back(static_cast<std::uint8_t>(rgb[channel]));
            pixels.push_back(255);
        }
    }
    return eng::Texture2D::from_pixels(side, side, pixels, true);
}

eng::MeshData fragment_mesh() {
    auto mesh = eng::MeshData::unit_cube();
    for (auto& vertex_data : mesh.vertices) {
        if (vertex_data.position.x > 0)
            vertex_data.position.y = vertex_data.position.y * 0.07f + 0.23f;
    }
    return mesh;
}

}  // namespace

BreakEffects::BreakEffects() : glass_(eng::Shader::create("glass", vertex, fragment)) {}

void BreakEffects::install(eng::PhysicsWorld& world, std::span<const Breakable> pieces) {
    if (!pieces.empty() && !crate_) {
        crate_.emplace(crate_texture());
        fragment_.emplace(eng::GpuMesh::upload(fragment_mesh()));
    }
    pieces_.assign(pieces.begin(), pieces.end());
    collision_.install(world, pieces_);
    broken_ = 0;
    fragments_.clear();
    rebuild();
}

void BreakEffects::rebuild() {
    panes_.clear();
    objects_.clear();
    for (std::size_t i = 0; i < pieces_.size(); ++i) {
        if (broken_ & (std::uint64_t{1} << i))
            continue;
        const auto& p = pieces_[i];
        if (p.kind == BreakKind::Crate) {
            objects_.push_back({Mesh::Crate, box(p.center, p.size), glm::vec3{1}});
            continue;
        }
        panes_.push_back(p);
        // The shortest axis is the pane normal, including for skylights.
        const int axis = p.size.x < p.size.z ? 0 : 2;
        const int normal = p.size.y < p.size[axis] ? 1 : axis;
        for (int j = 1; j <= 2; ++j) {
            const int a = (normal + j) % 3;
            auto size = p.size;
            size[a] = std::min(0.065f, p.size[a] * 0.1f);
            size[normal] += 0.025f;
            if (j == 2)
                size[(normal + 1) % 3] -= 2.0f * std::min(0.065f, size[(normal + 1) % 3] * 0.1f);
            for (float sign : {-1.0f, 1.0f}) {
                auto center = p.center;
                center[a] += sign * (p.size[a] - size[a]) * 0.5f;
                objects_.push_back({Mesh::Frame, box(center, size), {0.075f, 0.15f, 0.19f}});
            }
        }
    }
    fixed_count_ = objects_.size();
}

std::vector<Breakable> BreakEffects::apply(eng::PhysicsWorld& world, std::uint64_t broken,
                                           bool silent) {
    if (silent || (broken_ & ~broken))
        fragments_.clear();
    if (broken == broken_)
        return {};
    const auto fresh = broken & ~broken_;
    collision_.apply(world, broken);
    broken_ = broken;
    rebuild();
    std::vector<Breakable> sounds;
    if (!silent) {
        for (std::size_t i = 0; i < pieces_.size(); ++i) {
            if (fresh & (std::uint64_t{1} << i)) {
                burst(pieces_[i]);
                sounds.push_back(pieces_[i]);
            }
        }
    }
    return sounds;
}

void BreakEffects::burst(const Breakable& piece) {
    const bool glass = piece.kind == BreakKind::Glass;
    std::uniform_real_distribution<float> unit(-1.0f, 1.0f);
    const auto sample = [&] { return unit(random_); };
    for (int i = 0; i < (glass ? 40 : 24) && fragments_.size() < 160; ++i) {
        const glm::vec3 offset{sample(), sample(), sample()};
        const auto size =
            glass ? glm::vec3{0.16f, 0.095f, 0.009f} : glm::vec3{0.32f, 0.037f, 0.025f};
        const auto tint = glass ? glm::vec3{0.65f, 1.45f, 1.85f} : glm::vec3{0.72f, 0.32f, 0.09f};
        fragments_.push_back({piece.center + offset * piece.size * 0.5f,
                              offset * 2.4f + glm::vec3{sample(), 1.8f, sample()},
                              glm::normalize(glm::vec3{sample(), 0.5f, sample()}),
                              size * (1.0f + 0.6f * sample()), tint * (1.0f + 0.36f * sample()),
                              sample() * 3.14f, 16.0f * sample(), 0.72f + sample() * 0.21f});
    }
}

std::span<const BreakEffects::Object> BreakEffects::opaque(float dt) {
    objects_.resize(fixed_count_);
    random_.discard(1);
    for (auto& f : fragments_) {
        f.lifetime -= dt;
        if (f.lifetime <= 0)
            continue;
        f.position += f.velocity * dt;
        f.velocity.y -= 12.0f * dt;
        f.angle += f.spin * dt;
        const auto model = glm::rotate(glm::translate(glm::mat4{1}, f.position), f.angle, f.axis);
        objects_.push_back(
            {Mesh::Fragment, glm::scale(model, f.size * std::min(1.0f, f.lifetime * 5)), f.tint});
    }
    std::erase_if(fragments_, [](const auto& f) { return f.lifetime <= 0; });
    return objects_;
}

void BreakEffects::draw_crate(const eng::GpuMesh& cube, const eng::Texture2D& white) const {
    crate_->bind(0);
    cube.draw();
    white.bind(0);
}

int BreakEffects::draw_glass(const eng::GpuMesh& cube, const glm::mat4& vp, glm::vec3 eye) {
    if (panes_.empty())
        return 0;
    std::sort(panes_.begin(), panes_.end(), [&](const auto& a, const auto& b) {
        return glm::distance(eye, a.center) > glm::distance(eye, b.center);
    });
    glass_->bind();
    glass_->set_mat4("vp", vp);
    glass_->set_vec3("eye", eye);
    glEnable(GL_CULL_FACE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glDepthMask(GL_FALSE);
    for (const auto& pane : panes_) {
        glass_->set_vec3("center", pane.center);
        glass_->set_vec3("size", pane.size);
        cube.draw();
    }
    glDepthMask(GL_TRUE);
    glDisable(GL_BLEND);
    glDisable(GL_CULL_FACE);
    return static_cast<int>(panes_.size());
}

}  // namespace game
