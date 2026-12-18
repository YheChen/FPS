#include "engine/assets/gltf_loader.h"

#include <array>
#include <cmath>
#include <cstddef>
#include <fstream>
#include <optional>
#include <string>
#include <string_view>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <glm/glm.hpp>

#include "tests/server/temp_dir.h"

namespace {

std::optional<eng::GltfModel> load_scene(std::string_view fields) {
    const test::TempDir dir;
    const auto path = dir.file("scene.gltf");
    std::ofstream out{path};
    out << R"({"asset":{"version":"2.0"},)" << fields << "}";
    out.close();
    REQUIRE(out.good());
    return eng::load_gltf(path, false);
}

TEST_CASE("glTF imports alpha modes, cutout thresholds and base opacity", "[gltf][map]") {
    const auto model = load_scene(R"("materials":[
        {}, {"alphaMode":"OPAQUE"}, {"alphaMode":"MASK"},
        {"alphaMode":"MASK","alphaCutoff":0.375},
        {"alphaMode":"BLEND","pbrMetallicRoughness":{"baseColorFactor":[1,1,1,0.25]}}
    ])");
    REQUIRE(model);
    REQUIRE(model->materials.size() == 5);
    const auto& materials = model->materials;
    CHECK(materials[0].alpha_mode == eng::AlphaMode::Opaque);
    CHECK(materials[1].alpha_mode == eng::AlphaMode::Opaque);
    CHECK(materials[2].alpha_mode == eng::AlphaMode::Mask);
    CHECK(materials[2].alpha_cutoff == 0.5f);
    CHECK(materials[3].alpha_mode == eng::AlphaMode::Mask);
    CHECK(materials[3].alpha_cutoff == 0.375f);
    CHECK(materials[4].alpha_mode == eng::AlphaMode::Blend);
    CHECK(materials[4].base_color.a == 0.25f);
    CHECK_FALSE(load_scene(R"("materials":[{"alphaMode":"MASK","alphaCutoff":-1}])"));
}

TEST_CASE("maps without lighting retain the original sun, ambient and sky", "[gltf][map]") {
    const auto model = load_scene(R"("scenes":[{"extras":{"other":{"lighting":false}}}])");
    REQUIRE(model);
    const auto& light = model->lighting;
    CHECK(light.sun_direction == glm::vec3(-0.4f, -1.0f, -0.3f));
    CHECK(light.sun_color == glm::vec3(1.0f, 0.97f, 0.9f));
    CHECK(light.sun_intensity == 1.0f);
    CHECK(light.ambient == glm::vec3(0.20f, 0.22f, 0.26f));
    CHECK(light.horizon_color == glm::vec3(0.38f, 0.44f, 0.54f));
    CHECK(light.zenith_color == glm::vec3(0.09f, 0.18f, 0.40f));
    CHECK(light.ground_color == glm::vec3(0.13f, 0.13f, 0.14f));
    CHECK(light.sky_sun_color == glm::vec3(1.0f, 0.94f, 0.82f));
    CHECK(light.fog_density == 0.011f);
    CHECK(light.fog_start == 6.0f);
    CHECK(light.fog_falloff == 0.17f);
    CHECK(model->lamps.empty());

    const auto partial = load_scene(R"("scenes":[{"extras":{"lighting":{"sun_intensity":0}}}])");
    REQUIRE(partial);
    CHECK(partial->lighting.sun_intensity == 0.0f);
    CHECK(partial->lighting.ambient == light.ambient);
}

TEST_CASE("glTF lighting comes from the selected scene", "[gltf][map]") {
    const auto model = load_scene(R"("scene":1,"scenes":[
        {"extras":{"lighting":{"sun_intensity":0}}},
        {"extras":{"other":42,"lighting":{
            "sun_direction":[2,-3,0],"sun_color":[1,0.75,0],"sun_intensity":2.25,
            "ambient":[0,0.25,0.5],"horizon_color":[1,0.25,0.5],"zenith_color":[0,0,1],
            "ground_color":[0,0.25,0],"sky_sun_color":[1,0,0],
            "fog_density":0,"fog_start":13,"fog_falloff":0.125
        }}}
    ])");
    REQUIRE(model);
    const auto& light = model->lighting;
    CHECK(light.sun_direction == glm::vec3(2, -3, 0));
    CHECK(light.sun_color == glm::vec3(1.0f, 0.75f, 0.0f));
    CHECK(light.sun_intensity == 2.25f);
    CHECK(light.ambient == glm::vec3(0.0f, 0.25f, 0.5f));
    CHECK(light.horizon_color == glm::vec3(1.0f, 0.25f, 0.5f));
    CHECK(light.zenith_color == glm::vec3(0, 0, 1));
    CHECK(light.ground_color == glm::vec3(0.0f, 0.25f, 0.0f));
    CHECK(light.sky_sun_color == glm::vec3(1, 0, 0));
    CHECK(light.fog_density == 0.0f);
    CHECK(light.fog_start == 13.0f);
    CHECK(light.fog_falloff == 0.125f);
}

TEST_CASE("glTF rejects ambiguous, malformed or out-of-range lighting", "[gltf][map]") {
    for (const auto* block : {"null",
                              "[]",
                              R"({},"lighting":{})",
                              R"({"sun_intensity":1,"sun_intensity":2})",
                              R"({"snu_color":[1,1,1]})",
                              R"({"sun_direction":[0,0,0]})",
                              R"({"sun_direction":[0,1e30,0]})",
                              R"({"sun_direction":[1,2]})",
                              R"({"sun_intensity":-1})",
                              R"({"sun_intensity":1e100})",
                              R"({"sun_intensity":false})",
                              R"({"fog_density":-1})",
                              R"({"fog_start":-10})",
                              R"({"fog_falloff":-1})",
                              R"({"fog_density":"0"})",
                              R"({"fog_start":1e80})",
                              R"({"fog_falloff":false})",
                              R"({"fog_density":0.5,"fog_density":0})",
                              R"({"ambient":[1,"0",1]})",
                              R"({"zenith_color":[1,0,0,1]})",
                              R"({"sky_sun_color":[1.01,0,1]})",
                              R"({"ground_color":[0,0,-1]})"}) {
        CAPTURE(block);
        CHECK_FALSE(load_scene(std::string{R"("scenes":[{"extras":{"lighting":)"} + block + "}}]"));
    }
}

TEST_CASE("glTF lamp instances follow their scene hierarchy and local minus Z", "[gltf][map]") {
    const auto model = load_scene(R"(
        "extensionsUsed":["KHR_lights_punctual"],
        "extensions":{"KHR_lights_punctual":{"lights":[
            {"type":"point"},
            {"type":"spot","color":[1,0.5,0],"range":7,"intensity":20,
             "spot":{"innerConeAngle":0.25,"outerConeAngle":0.5}},
            {"type":"directional"}
        ]}},
        "scene":1,"scenes":[{"nodes":[5]},{"nodes":[0,1,3,4]}],
        "nodes":[
            {"translation":[1,2,3],"extensions":{"KHR_lights_punctual":{"light":0}}},
            {"translation":[5,2,1],"rotation":[-0.70710678,0,0,0.70710678],
             "scale":[2,3,4],"children":[2]},
            {"translation":[1,0,0],"extensions":{"KHR_lights_punctual":{"light":1}}},
            {"translation":[4,5,6],"extensions":{"KHR_lights_punctual":{"light":0}}},
            {"extensions":{"KHR_lights_punctual":{"light":2}}},
            {"extensions":{"KHR_lights_punctual":{"light":0}}}
        ])");
    REQUIRE(model);
    REQUIRE(model->lamps.size() == 3);
    const auto& point = model->lamps[0];
    CHECK_FALSE(point.spot);
    CHECK(point.position == glm::vec3(1, 2, 3));
    CHECK(point.color == glm::vec3(1.0f));
    CHECK(point.intensity == 1.0f);
    CHECK(point.range == 0.0f);
    const auto& spot = model->lamps[1];
    CHECK(spot.spot);
    CHECK(spot.position == glm::vec3(7, 2, 1));
    CHECK(glm::distance(spot.direction, glm::vec3(0, -1, 0)) < 1e-5f);
    CHECK(spot.color == glm::vec3(1.0f, 0.5f, 0.0f));
    CHECK(spot.intensity == 20.0f);
    CHECK(spot.range == 7.0f);
    CHECK(spot.inner_cos == Catch::Approx(std::cos(0.25f)));
    CHECK(spot.outer_cos == Catch::Approx(std::cos(0.5f)));
    CHECK(model->lamps[2].position == glm::vec3(4, 5, 6));
}

TEST_CASE("glTF rejects invalid lamp ranges, colours and spot cones", "[gltf][map]") {
    for (const auto* lamp :
         {R"({"type":"point","intensity":-1})", R"({"type":"point","range":-1})",
          R"({"type":"point","intensity":1e30})", R"({"type":"point","color":[0,0,1.1]})",
          R"({"type":"spot","spot":{"innerConeAngle":-1}})",
          R"({"type":"spot","spot":{"innerConeAngle":0.3,"outerConeAngle":0.2}})",
          R"({"type":"spot","spot":{"outerConeAngle":1.6}})"}) {
        CAPTURE(lamp);
        CHECK_FALSE(
            load_scene(std::string{R"("extensions":{"KHR_lights_punctual":{"lights":[)"} + lamp +
                       R"(]}},"nodes":[{"extensions":{"KHR_lights_punctual":{"light":0}}}])"));
    }
}

TEST_CASE("the nearest eight lamps are picked in 3D with stable ties", "[map][lighting]") {
    CHECK(eng::nearest_lamps({}, {}).empty());
    std::array<eng::GltfLamp, 11> lamps{};
    for (std::size_t i = 0; i < lamps.size(); ++i)
        lamps[i].position = {static_cast<float>(i), 0, 0};
    lamps[0].position = {5, 10, 0};
    lamps[10].position = {5, 0, 9};
    const auto nearest = eng::nearest_lamps(lamps, {5, 0, 0});
    REQUIRE(nearest.size() == 8);
    // The lamps at 1 and 9 tie for last place; the earlier instance wins.
    constexpr std::array expected{5, 4, 6, 3, 7, 2, 8, 1};
    for (std::size_t i = 0; i < expected.size(); ++i)
        CHECK(nearest[i].position.x == static_cast<float>(expected[i]));
    const auto moved = eng::nearest_lamps(lamps, {5, 0, 10});
    REQUIRE(moved.size() == 8);
    CHECK(moved.front().position == lamps[10].position);
}

}  // namespace
