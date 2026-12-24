#include "game/client/minimap_plan.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <map>
#include <span>
#include <utility>
#include <vector>

#include "engine/physics/character_controller.h"
#include "game/shared/box_map.h"

namespace game {
namespace {

constexpr eng::CharacterConfig kPlayer;
constexpr int kMaxSide = 320;
constexpr std::size_t kMaxLayers = 4;
using Colour = std::array<std::uint8_t, 4>;
constexpr Colour kFloor{64, 84, 99, 236};
constexpr Colour kWall{170, 193, 205, 255};

glm::vec2 xz(glm::vec3 p) {
    return {p.x, p.z};
}

struct Triangle {
    std::array<glm::vec3, 3> points;
    std::size_t piece;
    bool floor;
};

void paint(MinimapLayer& layer, int width, int x, int z, const Colour& colour) {
    const auto index = static_cast<std::size_t>(z * width + x) * colour.size();
    std::copy(colour.begin(), colour.end(), layer.pixels.data() + index);
}

float cross(glm::vec2 a, glm::vec2 b) {
    return a.x * b.y - a.y * b.x;
}

// Test pixel centres in the projected triangle. Up-facing triangles have
// clockwise winding in XZ. Include shared edges on both sides of a seam.
void floor_triangle(MinimapPlan& plan, const Triangle& triangle) {
    const auto& [a, b, c] = triangle.points;
    const glm::vec2 size{plan.width, plan.height};
    const auto p = plan.uv(a) * size;
    const auto q = plan.uv(b) * size;
    const auto r = plan.uv(c) * size;
    const auto area = cross(r - p, q - p);
    if (area <= 0.0f)
        return;
    const auto lo = glm::ivec2{glm::min(p, glm::min(q, r))};
    const auto hi = glm::ivec2{glm::max(p, glm::max(q, r))};
    for (int z = lo.y; z <= hi.y; ++z) {
        for (int x = lo.x; x <= hi.x; ++x) {
            const auto delta = glm::vec2{x, z} + 0.5f - p;
            const float u = cross(r - p, delta) / area;
            const float v = cross(delta, q - p) / area;
            if (u < -1e-5f || v < -1e-5f || u + v > 1.00001f)
                continue;
            const float y = a.y + u * (b.y - a.y) + v * (c.y - a.y);
            // Short raised platforms share the surrounding ground, while
            // stacked floors with headroom have independent plans.
            for (auto& layer : plan.layers)
                if (std::abs(y - layer.floor_y) < kPlayer.height)
                    paint(layer, plan.width, x, z, kFloor);
        }
    }
}

// A vertical triangle has no projected area. Cut it at waist height to
// preserve the walls around a doorway without closing the opening with
// the lintel. Trace open edges too, since some kit meshes are one-sided.
void wall_section(const MinimapPlan& plan, MinimapLayer& layer, const Triangle& triangle,
                  std::vector<std::pair<int, int>>& crossings) {
    const float y = layer.floor_y + 0.75f;
    std::array<glm::vec2, 2> ends;
    std::size_t count = 0;
    const auto& corners = triangle.points;
    for (std::size_t i = 0; i < corners.size(); ++i) {
        const auto& a = corners[i];
        const auto& b = corners[(i + 1) % corners.size()];
        if ((a.y > y) == (b.y > y))
            continue;
        const auto point = glm::mix(a, b, (y - a.y) / (b.y - a.y));
        ends[count++] = plan.uv(point) * glm::vec2{plan.width, plan.height};
    }
    if (count != 2)
        return;
    auto& [a, b] = ends;
    if (a.y > b.y)
        std::swap(a, b);
    const int steps = std::max(1, static_cast<int>(std::ceil(glm::distance(a, b))));
    for (int i = 0; i <= steps; ++i) {
        const auto pixel =
            glm::ivec2{glm::mix(a, b, static_cast<float>(i) / static_cast<float>(steps))};
        paint(layer, plan.width, pixel.x, pixel.y, kWall);
    }
    // Count each shared endpoint only once. A horizontal edge contributes
    // no crossings, so the denominator below is nonzero.
    for (int z = static_cast<int>(std::ceil(a.y - 0.5f)); static_cast<float>(z) + 0.5f < b.y; ++z) {
        const float t = (static_cast<float>(z) + 0.5f - a.y) / (b.y - a.y);
        crossings.emplace_back(z, static_cast<int>(glm::mix(a.x, b.x, t)));
    }
}

// Pair crossings within each collision piece. An open edge must never
// flood the space to a neighbouring wall on the opposite side of the map.
void fill_walls(const MinimapPlan& plan, MinimapLayer& layer,
                std::vector<std::pair<int, int>>& crossings) {
    std::sort(crossings.begin(), crossings.end());
    for (std::size_t first = 0; first < crossings.size();) {
        const int z = crossings[first].first;
        auto last = first + 1;
        while (last < crossings.size() && crossings[last].first == z)
            ++last;
        if ((last - first) % 2 == 0) {
            for (auto i = first; i < last; i += 2) {
                for (int x = crossings[i].second; x <= crossings[i + 1].second; ++x)
                    paint(layer, plan.width, x, z, kWall);
            }
        }
        first = last;
    }
    crossings.clear();
}

}  // namespace

std::size_t MinimapPlan::layer_for(float feet_y) const {
    // Keep the lower layout through a standard jump (1.2 m apex).
    // A small tolerance lets the band change on the last ramp step.
    for (std::size_t i = layers.size(); i > 1; --i)
        if (layers[i - 1].floor_y <= feet_y + 0.15f)
            return i - 1;
    return 0;
}

glm::vec2 MinimapPlan::uv(glm::vec3 world) const {
    return (xz(world) - min_xz) / (max_xz - min_xz);
}

glm::vec2 minimap_offset(glm::vec3 world, glm::vec3 observer, float yaw, bool rotate) {
    const auto d = xz(world - observer);
    if (!rotate)
        return d;
    const float c = std::cos(yaw);
    const float s = std::sin(yaw);
    return {d.x * c + d.y * s, d.y * c - d.x * s};
}

MinimapPlan make_minimap_plan(const BoxMap& map) {
    return make_minimap_plan(box_meshes(map));
}

MinimapPlan make_minimap_plan(std::span<const MapMesh> meshes) {
    std::vector<Triangle> triangles;
    std::map<float, float> areas;
    glm::vec2 lo{std::numeric_limits<float>::max()};
    glm::vec2 hi = -lo;
    const auto walkable = std::cos(glm::radians(kPlayer.max_slope_degrees));
    for (std::size_t piece = 0; piece < meshes.size(); ++piece) {
        const auto& part = meshes[piece];
        const auto& indices = part.mesh.indices;
        const auto point = [&](std::size_t i) {
            return glm::vec3{part.transform *
                             glm::vec4{part.mesh.vertices[indices[i]].position, 1.0f}};
        };
        for (std::size_t i = 0; i + 2 < indices.size(); i += 3) {
            const auto count = part.mesh.vertices.size();
            if (indices[i] >= count || indices[i + 1] >= count || indices[i + 2] >= count)
                continue;
            const auto a = point(i);
            const auto b = point(i + 1);
            const auto c = point(i + 2);
            const auto normal = glm::cross(b - a, c - a);
            const float length = glm::length(normal);
            if (!std::isfinite(length) || length <= 1e-8f)
                continue;
            const float up = normal.y / length;
            if (up <= -walkable || (part.player_clip && up >= walkable))
                continue;
            if (up > 0.99f) {
                // Group nearly coplanar tiles. Weight by projected area so
                // a detailed railing cannot outrank a single broad deck.
                const float y = (a.y + b.y + c.y) / 3.0f;
                areas[std::round(y * 10.0f) / 10.0f] += normal.y;
            }
            lo = glm::min(lo, glm::min(xz(a), glm::min(xz(b), xz(c))));
            hi = glm::max(hi, glm::max(xz(a), glm::max(xz(b), xz(c))));
            triangles.push_back({{a, b, c}, piece, up >= walkable});
        }
    }
    if (areas.empty()) {
        // A small custom map may consist entirely of sloping ground.
        const auto ramp = std::find_if(triangles.begin(), triangles.end(),
                                       [](const Triangle& t) { return t.floor; });
        if (ramp == triangles.end())
            return {};
        areas[ramp->points[0].y] = 1.0f;
    }

    MinimapPlan plan;
    // Square texels with a one-texel transparent border. Bound storage
    // independently of the world extent and the number of source meshes.
    const auto span = hi - lo;
    const float step = std::max(0.2f, std::max(span.x, span.y) / static_cast<float>(kMaxSide - 2));
    if (!std::isfinite(step))
        return {};
    plan.width = std::min(kMaxSide, static_cast<int>(std::ceil(span.x / step)) + 2);
    plan.height = std::min(kMaxSide, static_cast<int>(std::ceil(span.y / step)) + 2);
    plan.min_xz = lo - step;
    plan.max_xz = plan.min_xz + glm::vec2{plan.width, plan.height} * step;
    if (plan.min_xz.x >= lo.x || plan.min_xz.y >= lo.y || plan.max_xz.x <= hi.x ||
        plan.max_xz.y <= hi.y)
        return {};
    const auto bytes = static_cast<std::size_t>(plan.width * plan.height) * 4;
    while (!areas.empty() && plan.layers.size() < kMaxLayers) {
        const auto best =
            std::max_element(areas.begin(), areas.end(),
                             [](const auto& a, const auto& b) { return a.second < b.second; });
        // An isolated stair tread does not establish its own storey.
        // The unnormalised cross product stores twice the projected area.
        if (!plan.layers.empty() && best->second < 4.0f)
            break;
        const float y = best->first;
        plan.layers.push_back({y, std::vector<std::uint8_t>(bytes)});
        std::erase_if(areas, [y](const auto& e) {
            // A landing can sit a step below a full storey, but
            // nothing directly underneath it has standing room.
            return e.first > y - kPlayer.height &&
                   e.first < y + kPlayer.height - kPlayer.step_height;
        });
    }
    std::sort(plan.layers.begin(), plan.layers.end(),
              [](const auto& a, const auto& b) { return a.floor_y < b.floor_y; });

    for (const auto& triangle : triangles)
        if (triangle.floor)
            floor_triangle(plan, triangle);
    std::vector<std::pair<int, int>> crossings;
    for (auto& layer : plan.layers) {
        std::size_t piece = 0;
        for (const auto& triangle : triangles) {
            if (triangle.floor)
                continue;
            if (piece != triangle.piece) {
                fill_walls(plan, layer, crossings);
                piece = triangle.piece;
            }
            wall_section(plan, layer, triangle, crossings);
        }
        fill_walls(plan, layer, crossings);
    }
    return plan;
}

}  // namespace game
