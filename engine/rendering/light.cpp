#include "engine/rendering/light.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>

#include <glm/gtc/matrix_transform.hpp>

#include "engine/rendering/camera.h"

namespace eng {

void Bounds::expand(const Bounds& box, const glm::mat4& transform) {
    if (box.empty()) {
        return;
    }
    for (const glm::vec3& corner : box.corners()) {
        expand(glm::vec3(transform * glm::vec4(corner, 1.0f)));
    }
}

std::array<glm::vec3, 8> Bounds::corners() const {
    return {
        glm::vec3{min.x, min.y, min.z}, glm::vec3{max.x, min.y, min.z},
        glm::vec3{min.x, max.y, min.z}, glm::vec3{max.x, max.y, min.z},
        glm::vec3{min.x, min.y, max.z}, glm::vec3{max.x, min.y, max.z},
        glm::vec3{min.x, max.y, max.z}, glm::vec3{max.x, max.y, max.z},
    };
}

glm::mat4 directional_light_view_projection(const glm::vec3& light_direction,
                                            const Bounds& bounds) {
    if (bounds.empty()) {
        return glm::mat4{1.0f};
    }

    const float length = glm::length(light_direction);
    if (length < 1e-6f) {
        return glm::mat4{1.0f};
    }
    const glm::vec3 direction = light_direction / length;

    // A fixed +Y up vector leaves empty triangles at the corners of a
    // rectangular arena. The minimum-area rectangle enclosing the projected
    // box has a side parallel to one of its edges. Try each edge direction
    // once at map load, skipping any that collapse to a point.
    constexpr glm::vec3 axes[] = {{1.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f}, {0.0f, 0.0f, 1.0f}};
    float best_area = std::numeric_limits<float>::max();
    glm::mat4 best{1.0f};
    for (const glm::vec3& up : axes) {
        if (std::abs(glm::dot(direction, up)) > 0.99999f) {
            continue;
        }
        const glm::mat4 view =
            glm::translate(glm::lookAt(glm::vec3{0.0f}, direction, up), -bounds.center());
        Bounds projected;
        projected.expand(bounds, view);
        const glm::vec3 size = projected.extent();
        const float area = size.x * size.y;
        if (area >= best_area) {
            continue;
        }
        best_area = area;
        // The light looks down -Z from the centre. Negative near distances
        // keep the casters behind the eye. Give a flat map nonzero depth.
        const glm::vec3 half = glm::max(size * 0.5f, glm::vec3{0.001f});
        best = glm::ortho(-half.x, half.x, -half.y, half.y, -half.z, half.z) * view;
    }
    return best;
}

ShadowCascades shadow_cascades(const glm::mat4& arena_light, const Camera& camera, int count,
                               int tile_resolution) {
    // The whole-map projection supplies a stable light basis and the full
    // depth interval. A caster well outside the camera can still shade a
    // nearby receiver. Only crop the two axes perpendicular to the light.
    const glm::mat3 rows = glm::transpose(glm::mat3(arena_light));
    const glm::vec3 span =
        2.0f / glm::vec3{glm::length(rows[0]), glm::length(rows[1]), glm::length(rows[2])};
    const float near_distance = std::max(0.001f, camera.near_plane);
    const float far_distance =
        std::max(near_distance, std::min(camera.far_plane, glm::length(span)));
    ShadowCascades result;
    result.matrices.fill(arena_light);
    result.splits = glm::vec4{far_distance};
    // Reserve space for half a texel of snapping and the soft PCF footprint.
    constexpr float guard = 4.0f;
    const float resolution = static_cast<float>(tile_resolution);
    if (count <= 1 || count > 4 || resolution <= 2.0f * guard)
        return result;

    // A radial split encloses every viewing direction, even at the corners
    // of a wide view. Turning or aiming down sights leaves the grid fixed.
    // The final tile always uses the tight fit of the complete arena.
    const glm::vec2 eye = glm::vec2(arena_light * glm::vec4(camera.position, 1.0f));
    for (int i = 0; i < count - 1; ++i) {
        const float t = static_cast<float>(i + 1) / static_cast<float>(count);
        const float linear = glm::mix(near_distance, far_distance, t);
        const float logarithmic = near_distance * std::pow(far_distance / near_distance, t);
        const float radius = glm::mix(linear, logarithmic, 0.8f);
        result.splits[i] = radius;

        // Express the crop in arena NDC. When an axis already fits the
        // whole arena, keep its original scale and origin. Otherwise move
        // only by integer texels, with no cumulative error from earlier frames.
        const glm::vec2 half =
            (2.0f * radius * resolution / (resolution - 2.0f * guard)) / glm::vec2(span);
        glm::mat4 crop{1.0f};
        for (int axis = 0; axis < 2; ++axis) {
            if (half[axis] < 1.0f) {
                const float texel = 2.0f * half[axis] / resolution;
                crop[axis][axis] = 1.0f / half[axis];
                crop[3][axis] = -std::round(eye[axis] / texel) * (2.0f / resolution);
            }
        }
        result.matrices[static_cast<std::size_t>(i)] = crop * arena_light;
    }
    return result;
}

float shadow_depth_scale(const glm::mat4& light_view_projection) {
    // The rotation preserves length. Each row therefore has length 2 / span
    // along that light-space axis, independent of how the arena is oriented.
    const glm::mat3 rows = glm::transpose(glm::mat3(light_view_projection));
    return glm::length(rows[2]) / std::min(glm::length(rows[0]), glm::length(rows[1]));
}

}  // namespace eng
