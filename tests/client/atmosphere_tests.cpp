#include <catch2/catch_test_macros.hpp>

#include "engine/assets/gltf_loader.h"
#include "engine/assets/paths.h"

TEST_CASE("Larger arenas keep long sightlines clear and use their own skies",
          "[atmosphere][assets]") {
    const auto root = eng::find_assets_root();
    REQUIRE(root);
    const auto load = [&](const char* name) {
        const auto model = eng::load_gltf(*root / "maps" / name, false);
        REQUIRE(model);
        return model->lighting;
    };
    const auto a = load("arena01.glb");
    const auto b = load("arena02.glb");
    const auto c = load("arena03.glb");
    const auto d = load("arena04.glb");
    CHECK(a.fog_density > b.fog_density);
    CHECK(b.fog_density > c.fog_density);
    CHECK(c.fog_density > d.fog_density);
    CHECK(d.fog_density > 0.0f);
    CHECK(d.fog_start > a.fog_start);
    CHECK(d.fog_falloff < a.fog_falloff);
    CHECK(a.horizon_color != b.horizon_color);
    CHECK(c.horizon_color != d.horizon_color);
    const auto rooftop = load("showcase.glb");
    CHECK(rooftop.fog_density == eng::GltfLighting{}.fog_density);
    CHECK(rooftop.horizon_color != a.horizon_color);
}
