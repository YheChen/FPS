#pragma once

#include <array>
#include <limits>

#include <glm/glm.hpp>

// Directional-light math. Headless-safe (no GL): this is the part of shadow
// mapping that is worth testing, so it lives in `engine` rather than
// `engine_platform`.
namespace eng {

struct Camera;

// Axis-aligned bounding box. `min > max` on any axis means "empty".
struct Bounds {
    glm::vec3 min{std::numeric_limits<float>::max()};
    glm::vec3 max{std::numeric_limits<float>::lowest()};

    bool empty() const { return min.x > max.x || min.y > max.y || min.z > max.z; }

    void expand(const glm::vec3& point) {
        min = glm::min(min, point);
        max = glm::max(max, point);
    }

    // Expands to contain a box that has been placed by `transform`.
    void expand(const Bounds& box, const glm::mat4& transform);

    glm::vec3 center() const { return (min + max) * 0.5f; }
    glm::vec3 extent() const { return max - min; }

    std::array<glm::vec3, 8> corners() const;
};

// View-projection matrix a directional light uses to render a shadow map
// that covers `bounds`. The projection is orthographic (a directional light
// has no position). Its rotation around the light direction is chosen per
// map to minimise the area covered by the shadow texture.
//
// `light_direction` points the way the light travels (down, for a sun); it
// need not be normalized. An empty `bounds` yields the identity matrix.
glm::mat4 directional_light_view_projection(const glm::vec3& light_direction, const Bounds& bounds);

// Select a tile using radial distance from the eye in metres. Each tile
// covers the map within that radius, including the inner tile's blend interval.
struct ShadowCascades {
    std::array<glm::mat4, 4> matrices;
    glm::vec4 splits;
};

// arena_light is the whole-map projection above, computed once per map.
// tile_resolution is the width of one quadrant of the depth atlas.
ShadowCascades shadow_cascades(const glm::mat4& arena_light, const Camera& camera, int count,
                               int tile_resolution);

// Converts a UV distance into a depth bias for the fitted orthographic
// projection. Multiply by 1 / resolution for one texel along the wider axis.
float shadow_depth_scale(const glm::mat4& light_view_projection);

}  // namespace eng
