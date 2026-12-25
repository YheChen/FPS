#include "engine/rendering/light.h"

#include <algorithm>
#include <cmath>
#include <cstddef>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <glm/gtc/matrix_transform.hpp>

#include "engine/rendering/camera.h"

namespace {

// Projects a world point through a light matrix into NDC.
glm::vec3 to_ndc(const glm::mat4& matrix, const glm::vec3& point) {
    const glm::vec4 clip = matrix * glm::vec4(point, 1.0f);
    return glm::vec3(clip) / clip.w;
}

bool inside_ndc(const glm::vec3& ndc, float slack = 1e-4f) {
    return ndc.x >= -1.0f - slack && ndc.x <= 1.0f + slack && ndc.y >= -1.0f - slack &&
           ndc.y <= 1.0f + slack && ndc.z >= -1.0f - slack && ndc.z <= 1.0f + slack;
}

eng::Bounds arena_like() {
    eng::Bounds bounds;
    bounds.expand({-20.0f, -1.0f, -20.0f});
    bounds.expand({20.0f, 4.5f, 20.0f});
    return bounds;
}

TEST_CASE("bounds start empty and grow to contain points", "[light]") {
    eng::Bounds bounds;
    CHECK(bounds.empty());

    bounds.expand({1.0f, 2.0f, 3.0f});
    CHECK_FALSE(bounds.empty());
    CHECK(bounds.center().x == Catch::Approx(1.0f));
    CHECK(bounds.extent().y == Catch::Approx(0.0f));

    bounds.expand({-1.0f, 6.0f, 3.0f});
    CHECK(bounds.min.x == Catch::Approx(-1.0f));
    CHECK(bounds.max.y == Catch::Approx(6.0f));
    CHECK(bounds.center().y == Catch::Approx(4.0f));
    CHECK(bounds.extent().x == Catch::Approx(2.0f));
}

TEST_CASE("bounds expand by a transformed box", "[light]") {
    eng::Bounds unit;
    unit.expand({-0.5f, -0.5f, -0.5f});
    unit.expand({0.5f, 0.5f, 0.5f});

    // A unit cube scaled 40x and lifted, the way an arena floor node is.
    glm::mat4 transform = glm::translate(glm::mat4{1.0f}, {0.0f, -0.5f, 0.0f});
    transform = glm::scale(transform, {40.0f, 1.0f, 40.0f});

    eng::Bounds world;
    world.expand(unit, transform);
    CHECK(world.min.x == Catch::Approx(-20.0f));
    CHECK(world.max.x == Catch::Approx(20.0f));
    CHECK(world.min.y == Catch::Approx(-1.0f));
    CHECK(world.max.y == Catch::Approx(0.0f));

    // Expanding by an empty box is a no-op, not a corruption.
    const eng::Bounds before = world;
    world.expand(eng::Bounds{}, glm::mat4{1.0f});
    CHECK(world.min.x == Catch::Approx(before.min.x));
    CHECK(world.max.y == Catch::Approx(before.max.y));
}

TEST_CASE("light projection covers every corner of the bounds", "[light]") {
    const eng::Bounds bounds = arena_like();

    // Several sun angles, including straight down (where a naive lookAt with
    // a +Y up vector degenerates).
    const glm::vec3 directions[] = {
        {-0.4f, -1.0f, -0.3f}, {0.0f, -1.0f, 0.0f},  {1.0f, -1.0f, 0.0f},
        {0.0f, -1.0f, 1.0f},   {-0.2f, -0.4f, 0.9f}, {0.0f, 1.0f, 0.0f},
    };

    for (const glm::vec3& direction : directions) {
        const glm::mat4 matrix = eng::directional_light_view_projection(direction, bounds);
        for (const glm::vec3& corner : bounds.corners()) {
            const glm::vec3 ndc = to_ndc(matrix, corner);
            INFO("direction " << direction.x << "," << direction.y << "," << direction.z);
            CHECK(inside_ndc(ndc));
        }
    }
}

TEST_CASE("light projection is fitted, not merely covering", "[light]") {
    const eng::Bounds bounds = arena_like();
    const glm::mat4 matrix = eng::directional_light_view_projection({0.0f, -1.0f, 0.0f}, bounds);

    // A tight fit means the extremes actually reach the edges of NDC. A
    // projection that covered twice the needed area would pass the
    // containment test above while wasting half the shadow map per axis.
    float max_abs_x = 0.0f;
    float max_abs_y = 0.0f;
    for (const glm::vec3& corner : bounds.corners()) {
        const glm::vec3 ndc = to_ndc(matrix, corner);
        max_abs_x = std::max(max_abs_x, std::abs(ndc.x));
        max_abs_y = std::max(max_abs_y, std::abs(ndc.y));
    }
    CHECK(max_abs_x == Catch::Approx(1.0f).margin(1e-4f));
    CHECK(max_abs_y == Catch::Approx(1.0f).margin(1e-4f));
}

TEST_CASE("large arenas use most of the shadow map at the gameplay sun angle", "[light]") {
    // Outer walls plus headroom for players, with a nonzero world origin.
    const glm::vec3 sizes[] = {{62.0f, 9.5f, 38.0f}, {98.0f, 11.5f, 130.0f}};
    for (const glm::vec3& size : sizes) {
        eng::Bounds bounds;
        bounds.min = {-23.0f, -1.0f, 7.0f};
        bounds.max = bounds.min + size;
        const glm::mat4 matrix =
            eng::directional_light_view_projection({-0.4f, -1.0f, -0.3f}, bounds);
        for (const glm::vec3& corner : bounds.corners()) {
            CHECK(inside_ndc(to_ndc(matrix, corner)));
        }

        // The projected floor is a parallelogram in the 2x2 NDC square.
        // A fixed world-up projection leaves over half the texture unused.
        const glm::vec2 x = glm::vec2(matrix[0]) * size.x;
        const glm::vec2 z = glm::vec2(matrix[2]) * size.z;
        const float coverage = std::abs(x.x * z.y - x.y * z.x) / 4.0f;
        CHECK(coverage > 0.8f);
    }
}

TEST_CASE("shadow bias tracks world texel size and the fitted depth range", "[light]") {
    eng::Bounds bounds;
    bounds.expand({-10.0f, -2.0f, -20.0f});
    bounds.expand({10.0f, 3.0f, 20.0f});
    const glm::vec3 sun{0.0f, -1.0f, 0.0f};
    const glm::mat4 shallow = eng::directional_light_view_projection(sun, bounds);
    CHECK(eng::shadow_depth_scale(shallow) == Catch::Approx(40.0f / 5.0f));

    bounds.max.y += 5.0f;
    const glm::mat4 deep = eng::directional_light_view_projection(sun, bounds);
    CHECK(eng::shadow_depth_scale(deep) == Catch::Approx(40.0f / 10.0f));
}

TEST_CASE("a flat receiver still has a finite light projection", "[light]") {
    eng::Bounds floor = arena_like();
    floor.max.y = floor.min.y;
    const glm::mat4 matrix = eng::directional_light_view_projection({0.0f, -1.0f, 0.0f}, floor);
    for (const glm::vec3& corner : floor.corners()) {
        CHECK(inside_ndc(to_ndc(matrix, corner)));
    }
    CHECK(std::isfinite(eng::shadow_depth_scale(matrix)));
}

TEST_CASE("a point above the bounds still projects inside the map", "[light]") {
    // Players stand on top of the geometry, so the caster volume has to
    // include headroom the static bounds do not.
    eng::Bounds bounds = arena_like();
    bounds.max.y += 2.5f;
    const glm::mat4 matrix = eng::directional_light_view_projection({-0.4f, -1.0f, -0.3f}, bounds);

    const glm::vec3 head{0.0f, 6.0f, 0.0f};  // on the center platform
    CHECK(inside_ndc(to_ndc(matrix, head)));
}

TEST_CASE("degenerate inputs fall back to identity", "[light]") {
    const eng::Bounds empty;
    CHECK(eng::directional_light_view_projection({0.0f, -1.0f, 0.0f}, empty) == glm::mat4{1.0f});
    CHECK(eng::directional_light_view_projection({0.0f, 0.0f, 0.0f}, arena_like()) ==
          glm::mat4{1.0f});
}

// arena04's perimeter, warehouse roof and 2.5 m of headroom.
constexpr eng::Bounds kFreightYard{{-49.0f, -1.0f, -65.0f}, {49.0f, 10.5f, 65.0f}};
constexpr glm::vec3 kSun{-0.4f, -1.0f, -0.3f};

TEST_CASE("cascade splits blend linear and log distances in both presets", "[light][cascade]") {
    const auto arena = eng::directional_light_view_projection(kSun, kFreightYard);
    eng::Camera camera;
    camera.far_plane = 100.0f;
    const auto high = eng::shadow_cascades(arena, camera, 4, 1024);
    const auto low = eng::shadow_cascades(arena, camera, 2, 512);
    CHECK(high.splits.w == camera.far_plane);
    CHECK(low.splits.y == high.splits.w);
    CHECK(low.splits.x == high.splits.y);
    float previous = camera.near_plane;
    for (int i = 0; i < 3; ++i) {
        const float fraction = static_cast<float>(i + 1) / 4.0f;
        const float linear = glm::mix(camera.near_plane, camera.far_plane, fraction);
        const float log_distance =
            camera.near_plane * std::pow(camera.far_plane / camera.near_plane, fraction);
        CHECK(high.splits[i] > previous);
        CHECK(high.splits[i] > log_distance);
        CHECK(high.splits[i] < linear);
        previous = high.splits[i];
    }
    // An Off preset can still populate the uniforms from its 1x1 dummy texture.
    const auto disabled = eng::shadow_cascades(arena, camera, 0, 0);
    for (const auto& projection : disabled.matrices)
        CHECK(projection == arena);
}

TEST_CASE("each radial split fits its receivers and preserves off-camera caster depth",
          "[light][cascade]") {
    eng::Camera camera;
    camera.position = {4.153f, 1.68f, 8.972f};
    for (const auto& sun : {kSun, glm::vec3{0.0f, -1.0f, 0.0f}}) {
        const auto arena = eng::directional_light_view_projection(sun, kFreightYard);
        const glm::mat3 basis = glm::transpose(glm::mat3(arena));
        for (int count : {2, 4}) {
            const int side = count == 2 ? 512 : 1024;
            const auto result = eng::shadow_cascades(arena, camera, count, side);
            for (int i = 0; i < count; ++i) {
                const auto& projection = result.matrices[static_cast<std::size_t>(i)];
                CAPTURE(count, i);
                for (const auto& corner : kFreightYard.corners()) {
                    const auto receiver = to_ndc(projection, corner);
                    CHECK(receiver.z == Catch::Approx(to_ndc(arena, corner).z));
                    if (i == count - 1)
                        CHECK(inside_ndc(receiver));
                }
                if (i == count - 1)
                    continue;
                // Extremes along the two light axes bound every point in
                // the sphere. Leave at least three texels for PCF after snapping.
                for (int axis = 0; axis < 2; ++axis) {
                    const auto along = glm::normalize(basis[axis]);
                    for (float sign : {-1.0f, 1.0f}) {
                        const auto edge = camera.position + sign * result.splits[i] * along;
                        const float coordinate = std::abs(to_ndc(projection, edge)[axis]);
                        CHECK(coordinate <= 1.0f - 6.0f / static_cast<float>(side));
                        CHECK(coordinate > 0.97f);
                    }
                }
                if (i == 0) {
                    // Compare world metres per texel against the original,
                    // single map at twice the side resolution.
                    CHECK(eng::shadow_depth_scale(projection) * 2.0f <
                          eng::shadow_depth_scale(arena));
                }
            }
        }
    }
}

TEST_CASE("turning and small camera motions leave the snapped cascade grid fixed",
          "[light][cascade]") {
    constexpr int side = 1024;
    const auto arena = eng::directional_light_view_projection(kSun, kFreightYard);
    eng::Camera camera;
    camera.position = kFreightYard.center();
    const auto start = eng::shadow_cascades(arena, camera, 4, side);
    camera.yaw = 2.7f;
    camera.pitch = -0.4f;
    camera.fov_y_degrees = 40.0f;
    const auto turned = eng::shadow_cascades(arena, camera, 4, side);
    CHECK(turned.splits == start.splits);
    CHECK(turned.matrices == start.matrices);

    const glm::vec3 row = glm::transpose(glm::mat3(start.matrices.front()))[0];
    const glm::vec3 step = glm::normalize(row) * (2.0f / (side * glm::length(row)));
    camera.position += 0.4f * step;
    CHECK(eng::shadow_cascades(arena, camera, 4, side).matrices == start.matrices);
    camera.position += 0.2f * step;
    const auto moved = eng::shadow_cascades(arena, camera, 4, side);
    const auto anchor = kFreightYard.center();
    const auto shift =
        to_ndc(start.matrices.front(), anchor) - to_ndc(moved.matrices.front(), anchor);
    CHECK(shift.x == Catch::Approx(2.0f / side).margin(1e-6f));
    CHECK(shift.y == 0.0f);
    CHECK(shift.z == 0.0f);
    CHECK(moved.matrices.back() == start.matrices.back());
}

}  // namespace
