#include "engine/rendering/decal_pool.h"

#include <cstddef>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

namespace {
using Catch::Approx;
using eng::DecalKind;
constexpr glm::vec3 kNormal{0, 0, 1};

TEST_CASE("Spray tiles use upright wall axes and stay inside the atlas", "[decals][cosmetics]") {
    eng::DecalPool pool;
    pool.add_tile(4, {}, kNormal, 1.0f);
    CHECK(pool.alive() == 0);
    pool.add_tile(0, {}, kNormal, 1.0f);
    pool.add_tile(1, {}, kNormal, 1.0f);
    pool.add_tile(2, {}, kNormal, 1.0f);
    REQUIRE(pool.alive() == 3);
    CHECK(pool[0].right == glm::vec3(1, 0, 0));
    CHECK(pool[0].up == glm::vec3(0, 1, 0));
    CHECK(pool[0].atlas_origin == glm::vec2(0.0f));
    CHECK(pool[1].atlas_origin == glm::vec2(0.5f, 0.0f));
    CHECK(pool[2].atlas_origin == glm::vec2(0.0f, 0.5f));
}

TEST_CASE("Decals overwrite the oldest impact and stay in draw order", "[decals]") {
    eng::DecalPool pool;
    for (std::size_t i = 0; i < 513; ++i) {
        pool.add(DecalKind::Concrete, {static_cast<float>(i), 0, 0}, kNormal, 0.2f);
    }
    REQUIRE(pool.alive() == 256);
    CHECK(pool[0].position.x == 257.0f);
    CHECK(pool[255].position.x == 512.0f);
    pool.clear();
    CHECK(pool.alive() == 0);
}

TEST_CASE("Decals fade over their last five seconds and expire independently", "[decals]") {
    eng::DecalPool pool;
    pool.add(DecalKind::Metal, {}, kNormal, 0.2f);
    pool.update(25.0f);
    CHECK(pool[0].opacity() == 1.0f);
    pool.add(DecalKind::Scorch, {}, kNormal, 2.0f);
    pool.update(2.5f);
    CHECK(pool[0].opacity() == Approx(0.5f));
    pool.update(2.5f);
    REQUIRE(pool.alive() == 1);
    CHECK(pool[0].opacity() == 1.0f);
    CHECK(pool[0].atlas_origin == glm::vec2(0.0f, 0.5f));
    pool.update(25.0f);
    CHECK(pool.alive() == 0);
}

TEST_CASE("Rotated decal faces point out of slopes, walls, floors and ceilings", "[decals]") {
    eng::DecalPool pool;
    pool.add(DecalKind::Concrete, {}, {}, 1.0f);
    CHECK(pool.alive() == 0);
    for (const glm::vec3 normal :
         {glm::vec3{2, 3, 1}, kNormal, glm::vec3{0, 1, 0}, glm::vec3{0, -1, 0}}) {
        pool.add(DecalKind::Blood, {}, normal, 0.6f, 0.31f);
        const auto& mark = pool[pool.alive() - 1];
        CHECK(glm::length(mark.right) == Approx(0.6f));
        CHECK(glm::length(mark.up) == Approx(0.6f));
        CHECK(glm::dot(glm::cross(mark.right, mark.up), glm::normalize(normal)) == Approx(0.36f));
        CHECK(mark.atlas_origin == glm::vec2(0.5f));
    }
}
}  // namespace
