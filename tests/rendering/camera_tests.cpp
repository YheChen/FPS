#include "engine/rendering/camera.h"

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <glm/glm.hpp>
#include <glm/gtc/constants.hpp>

#include <array>
#include <cmath>
#include <string_view>

#include "engine/assets/gltf_loader.h"
#include "game/client/map_preview.h"
#include "game/shared/move_config.h"

namespace {

using Catch::Approx;

TEST_CASE("the kit preview uses opposite teams and fixed motion inputs", "[camera][kit]") {
    eng::Camera camera;
    camera.position = {0, game::kMove.eye_height, 0};
    camera.yaw = 0;
    CHECK_FALSE(game::player_preview_pose("sitting"));
    for (const auto name : {std::string_view{"standing"}, std::string_view{"crouched"},
                            std::string_view{"running"}}) {
        REQUIRE(game::player_preview_pose(name));
        const auto actors = game::preview_players(camera, name);
        CHECK(actors[0].team != actors[1].team);
        CHECK(actors[0].motion.position.x < actors[1].motion.position.x);
        CHECK(actors[0].motion.pitch < actors[1].motion.pitch);
        for (const auto& actor : actors) {
            CHECK(actor.motion.position.y == 0.0f);
            CHECK(actor.motion.crouching == (name == "crouched"));
            CHECK((glm::length(actor.motion.velocity) > 0.0f) == (name == "running"));
        }
    }
}

TEST_CASE("preview markers frame a room at eye height without creating a player spawn",
          "[camera][maps]") {
    std::array<eng::GltfNode, 2> nodes{};
    nodes[0].name = "preview_5";
    nodes[0].transform[3] = {2.0f, 4.2f, -6.0f, 1.0f};
    nodes[1].name = "window_0";
    const auto camera = game::map_preview_camera(nodes, "preview_5", 1.2f, -0.2f);
    REQUIRE(camera);
    CHECK(camera->position.y == Approx(4.2f + game::kMove.eye_height));
    CHECK(camera->yaw == Approx(1.2f));
    CHECK(camera->pitch == Approx(-0.2f));
    CHECK_FALSE(game::map_preview_camera(nodes, "window_0", 0, 0));
    nodes[0].mesh = 0;
    CHECK_FALSE(game::map_preview_camera(nodes, "preview_5", 0, 0));
}

TEST_CASE("camera looks down -Z at rest", "[camera]") {
    const eng::Camera camera{};
    const glm::vec3 f = camera.forward();
    CHECK(f.x == Approx(0.0f).margin(1e-6));
    CHECK(f.y == Approx(0.0f).margin(1e-6));
    CHECK(f.z == Approx(-1.0f).margin(1e-6));
}

TEST_CASE("positive yaw turns right toward +X", "[camera]") {
    eng::Camera camera{};
    camera.yaw = glm::half_pi<float>();
    const glm::vec3 f = camera.forward();
    CHECK(f.x == Approx(1.0f).margin(1e-6));
    CHECK(f.z == Approx(0.0f).margin(1e-6));

    const glm::vec3 r = camera.right();
    CHECK(r.z == Approx(1.0f).margin(1e-6));  // right of +X facing is +Z
}

TEST_CASE("positive pitch looks up", "[camera]") {
    eng::Camera camera{};
    camera.pitch = glm::radians(45.0f);
    const glm::vec3 f = camera.forward();
    CHECK(f.y == Approx(std::sin(glm::radians(45.0f))));
    CHECK(f.z < 0.0f);
}

TEST_CASE("clamp_angles limits pitch and wraps yaw", "[camera]") {
    eng::Camera camera{};
    camera.pitch = glm::radians(120.0f);
    camera.yaw = glm::radians(370.0f);
    camera.clamp_angles();
    CHECK(camera.pitch == Approx(glm::radians(89.0f)));
    CHECK(camera.yaw == Approx(glm::radians(10.0f)).margin(1e-5));
}

TEST_CASE("view transforms the camera position to the origin", "[camera]") {
    eng::Camera camera{};
    camera.position = {3.0f, 2.0f, -5.0f};
    camera.yaw = 0.7f;
    camera.pitch = -0.3f;
    const glm::vec4 eye = camera.view() * glm::vec4(camera.position, 1.0f);
    CHECK(eye.x == Approx(0.0f).margin(1e-5));
    CHECK(eye.y == Approx(0.0f).margin(1e-5));
    CHECK(eye.z == Approx(0.0f).margin(1e-5));
}

TEST_CASE("projection encodes the vertical field of view", "[camera]") {
    eng::Camera camera{};
    camera.fov_y_degrees = 90.0f;
    camera.aspect = 2.0f;
    const glm::mat4 p = camera.projection();
    CHECK(p[1][1] == Approx(1.0f));  // 1/tan(45 deg)
    CHECK(p[0][0] == Approx(0.5f));  // divided by aspect
}

}  // namespace
