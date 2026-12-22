#include "game/client/horde_batch.h"

#include <array>
#include <cstddef>
#include <vector>

#include <catch2/catch_test_macros.hpp>
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include "game/shared/zombies.h"

namespace {

TEST_CASE("a horde shares one atlas and shadow draws read only its near prefix",
          "[zombies][atlas]") {
    game::HordeBatch batch{2};
    const std::array pose{glm::mat4{3.0f}, glm::mat4{4.0f}};
    const auto model = glm::scale(glm::mat4{1.0f}, glm::vec3{2.0f, 1.0f, 4.0f});
    const glm::vec4 tint{0.5f, 1.0f, 0.25f, 0.75f};
    REQUIRE(batch.append(glm::mat4{1.0f}, glm::vec4{1.0f}, pose, false));
    REQUIRE(batch.append(model, tint, pose, true));
    REQUIRE(batch.size() == 2);
    REQUIRE(batch.shadows() == 1);
    const auto data = batch.matrices();
    REQUIRE(data.size() == 6);
    CHECK(data[0][3] == tint);
    CHECK(data[1] == model * pose[0]);
    CHECK(data[2] == model * pose[1]);
    const glm::vec3 normal{1.0f, 1.0f, 1.0f};
    const auto expected =
        glm::transpose(glm::inverse(glm::mat3{model})) * (glm::mat3{pose[0]} * normal);
    CHECK(glm::mat3{data[0]} * (glm::mat3{data[1]} * normal) == expected);
    CHECK(data[3][3] == glm::vec4{1.0f});
    CHECK(data[4] == pose[0]);
}

TEST_CASE("the last actor fits and oversized rigs or incomplete rows never reach GL",
          "[zombies][atlas]") {
    constexpr auto joints = game::HordeBatch::kMaxJoints;
    game::HordeBatch batch{joints};
    const glm::mat4 model{1.0f};
    const glm::vec4 tint{1.0f};
    std::vector<glm::mat4> pose(joints, model);
    CHECK_FALSE(batch.append(model, tint, {}, true));
    for (std::size_t i = 0; i < game::kMaxZombies; ++i) {
        pose.back()[3][0] = static_cast<float>(i);
        REQUIRE(batch.append(model, tint, pose, (i % 2) == 1));
    }
    CHECK_FALSE(batch.append(model, tint, pose, true));
    CHECK(batch.shadows() == game::kMaxZombies / 2);
    REQUIRE(batch.size() == game::kMaxZombies);
    const auto data = batch.matrices();
    for (std::size_t i = 0; i < batch.size(); ++i) {
        const auto serial = static_cast<std::size_t>(data[(i + 1) * batch.stride() - 1][3][0]);
        CHECK((serial % 2 == 1) == (i < batch.shadows()));
    }
    batch.clear();
    CHECK(batch.size() == 0);
    CHECK(batch.shadows() == 0);
    CHECK(batch.append(model, tint, pose, true));
    pose.push_back(model);
    game::HordeBatch oversized{joints + 1};
    CHECK_FALSE(oversized.append(model, tint, pose, true));
}

TEST_CASE("culling respects arm reach at the edge and limits distant animation and shadows",
          "[zombies][atlas]") {
    const auto projection = glm::perspective(glm::radians(90.0f), 1.0f, 0.1f, 100.0f);
    CHECK(game::visible_zombie(projection, {0, 0, -10}, 1.7f));
    CHECK(game::visible_zombie(projection, {11, 0, -10}, 1.7f));
    CHECK_FALSE(game::visible_zombie(projection, {0, 0, 10}, 1.7f));
    CHECK_FALSE(game::visible_zombie(projection, {20, 0, -10}, 1.7f));
    CHECK_FALSE(game::visible_zombie(projection, {0, 0, -105}, 1.7f));
    CHECK(game::detailed_zombie({0, 0, -game::kZombieDetailRange}, glm::vec3{0}));
    CHECK_FALSE(game::detailed_zombie({0, 0, -game::kZombieDetailRange - 1.0f}, glm::vec3{0}));
}

}  // namespace
