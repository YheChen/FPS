#include "game/shared/map_chunks.h"

#include <cstddef>
#include <initializer_list>

#include <catch2/catch_test_macros.hpp>
#include <glm/glm.hpp>
#include <glm/gtc/matrix_transform.hpp>

#include "engine/assets/gltf_loader.h"
#include "game/client/map_draws.h"

namespace {

void instance(eng::GltfModel& model, const char* name, glm::vec3 offset) {
    auto& node = model.nodes.emplace_back();
    node.name = name;
    node.mesh = 0;
    node.transform = glm::translate(glm::mat4{1.0f}, offset);
}

// Compare the complete indexed triangle stream, including winding and repeated indices.
void check_chunk(const game::MapChunk& chunk, const eng::GltfPrimitive& source,
                 std::initializer_list<glm::vec3> offsets) {
    CHECK(chunk.material == source.material);
    const auto& mesh = chunk.mesh;
    REQUIRE(mesh.indices.size() == offsets.size() * source.mesh.indices.size());
    eng::Bounds expected;
    std::size_t i = 0;
    for (const auto& offset : offsets) {
        for (const auto index : source.mesh.indices) {
            const auto position = source.mesh.vertices[index].position + offset;
            expected.expand(position);
            REQUIRE(mesh.indices[i] < mesh.vertices.size());
            CHECK(mesh.vertices[mesh.indices[i]].position == position);
            ++i;
        }
    }
    CHECK(chunk.bounds.min == expected.min);
    CHECK(chunk.bounds.max == expected.max);
}

TEST_CASE("chunks keep each visible triangle once with its material and world bounds", "[map]") {
    eng::GltfModel model;
    model.materials.emplace_back().alpha_mode = eng::AlphaMode::Mask;
    auto& pieces = model.meshes.emplace_back().primitives;
    eng::MeshData panel;
    panel.vertices = {{{1, 0, 0}}, {{3, 0, 0}}, {{3, 1, 0}}, {{1, 1, 0}}};
    panel.indices = {0, 1, 2, 0, 2, 3};
    pieces.push_back({panel, 0});
    panel.indices = {0, 2, 3};
    panel.vertices[1].position.x = 100.0f;  // unused by this primitive
    pieces.push_back({panel, -1});

    const glm::vec3 a{0, 1, 1};
    const glm::vec3 b{17.5f, 1, 1};  // spans the boundary, centre still in cell zero
    const glm::vec3 c{18, 1, 1};     // centre at x=20 despite the pivot in cell zero
    const glm::vec3 d{-3, 1, 1};     // floor towards negative infinity
    const glm::vec3 e{0, 1, 21};
    instance(model, "wall", a);
    instance(model, "clip_ceiling", a);
    instance(model, "col_wall", a);
    model.nodes.emplace_back().name = "spawn_0";
    instance(model, "wall", c);
    instance(model, "vis_poster", b);
    instance(model, "wall", d);
    instance(model, "wall", e);

    const auto chunks = game::map_chunks(model);
    REQUIRE(chunks.size() == 8);
    for (std::size_t i = 0; i < pieces.size(); ++i) {
        check_chunk(chunks[i], pieces[i], {a, b});
        check_chunk(chunks[i + 2], pieces[i], {c});
        check_chunk(chunks[i + 4], pieces[i], {d});
        check_chunk(chunks[i + 6], pieces[i], {e});
    }
}

TEST_CASE("glass remains independently sortable within an opaque batch's cell", "[map]") {
    eng::GltfModel model;
    model.materials.emplace_back().alpha_mode = eng::AlphaMode::Blend;
    model.materials.emplace_back();
    auto& pieces = model.meshes.emplace_back().primitives;
    pieces.push_back({eng::MeshData::unit_cube(), 0});
    pieces.push_back({eng::MeshData::unit_cube(), 1});
    const glm::vec3 a{1, 1, 1};
    const glm::vec3 b{1, 1, 4};
    instance(model, "window", a);
    instance(model, "window", b);

    const auto chunks = game::map_chunks(model);
    REQUIRE(chunks.size() == 3);
    check_chunk(chunks[0], pieces[0], {a});
    check_chunk(chunks[1], pieces[1], {a, b});
    check_chunk(chunks[2], pieces[0], {b});
    CHECK(chunks[1].mesh.vertices.front().tangent == glm::vec4{0.0f});
}

TEST_CASE("mirrored nonuniform scale preserves the tangent frame and front face", "[map]") {
    eng::GltfModel model;
    auto& mesh = model.meshes.emplace_back().primitives.emplace_back().mesh;
    const auto normal = glm::normalize(glm::vec3{1, -1, 0});
    mesh.vertices = {
        {{0, 0, 0}, normal, {0, 0}}, {{1, 1, 0}, normal, {1, 0}}, {{0, 0, 1}, normal, {0, 1}}};
    mesh.indices = {0, 1, 2};
    eng::generate_tangents(mesh);
    instance(model, "ramp", {5, 2, 4});
    auto& transform = model.nodes.front().transform;
    transform = glm::scale(transform, {-2, 3, 4});

    const auto chunks = game::map_chunks(model);
    REQUIRE(chunks.size() == 1);
    const auto& result = chunks.front().mesh;
    REQUIRE(result.indices.size() == 3);
    REQUIRE(result.vertices.size() == 3);
    const auto& a = result.vertices.at(result.indices[0]);
    const auto& b = result.vertices.at(result.indices[1]);
    const auto& c = result.vertices.at(result.indices[2]);
    CHECK(glm::dot(glm::cross(b.position - a.position, c.position - a.position), a.normal) > 0.0f);
    CHECK(glm::distance(a.normal, glm::normalize(glm::vec3{-3, -2, 0})) < 1e-6f);
    CHECK(glm::distance(glm::vec3{a.tangent}, glm::normalize(glm::vec3{-2, 3, 0})) < 1e-6f);
    CHECK(a.tangent.w == -1.0f);
    CHECK(c.uv == glm::vec2{1, 0});
    CHECK(c.position == glm::vec3{3, 5, 4});
    CHECK(mesh.vertices[1].position == glm::vec3{1, 1, 0});
}

TEST_CASE("each clip plane rejects only boxes wholly outside it", "[map]") {
    const glm::mat4 clip{1.0f};
    CHECK_FALSE(game::in_view(clip, {}));
    CHECK(game::in_view(clip, {glm::vec3{-10.0f}, glm::vec3{10.0f}}));
    for (int axis = 0; axis < 3; ++axis) {
        for (float sign : {-1.0f, 1.0f}) {
            CAPTURE(axis, sign);
            const auto visible = [&](float distance) {
                glm::vec3 center{0.0f};
                center[axis] = sign * distance;
                return game::in_view(clip, {center - 0.25f, center + 0.25f});
            };
            CHECK(visible(0.5f));
            CHECK(visible(1.0f));
            CHECK(visible(1.25f));
            CHECK_FALSE(visible(1.5f));
        }
    }
}

TEST_CASE("perspective culling follows the camera and handles boxes behind it", "[map]") {
    const auto view = glm::lookAt(glm::vec3{2, 0, 0}, glm::vec3{3, 0, 0}, glm::vec3{0, 1, 0});
    const auto vp = glm::perspective(glm::radians(90.0f), 1.0f, 1.0f, 10.0f) * view;
    CHECK(game::in_view(vp, {{6, -1, 3}, {7, 1, 4}}));
    CHECK_FALSE(game::in_view(vp, {{6, -1, 6}, {7, 1, 7}}));
    CHECK_FALSE(game::in_view(vp, {{0, -1, -1}, {1, 1, 1}}));
    CHECK_FALSE(game::in_view(vp, {{2, -1, -1}, {2.5f, 1, 1}}));
    CHECK_FALSE(game::in_view(vp, {{13, -1, -1}, {14, 1, 1}}));
}

TEST_CASE("Packed map draws keep world vertices, winding and gaps between opaque runs", "[map]") {
    eng::GltfModel model;
    model.materials.emplace_back();
    model.materials.emplace_back().alpha_mode = eng::AlphaMode::Mask;
    model.materials.emplace_back().alpha_mode = eng::AlphaMode::Blend;
    auto& primitives = model.meshes.emplace_back().primitives;
    for (int material : {0, -1, 1, 2})
        primitives.push_back({eng::MeshData::unit_cube(), material});
    instance(model, "crate", {0, 2, 0});
    instance(model, "stack", {30, 1, 4});
    model.nodes.back().transform[0][0] = -1;

    const auto chunks = game::map_chunks(model);
    REQUIRE(chunks.size() == 8);
    eng::MeshData packed;
    std::size_t vertices = 0;
    std::size_t indices = 0;
    for (const auto& chunk : chunks) {
        const auto draw = game::append_map_draw(packed, chunk.mesh);
        CHECK(draw.first == indices);
        CHECK(draw.count == chunk.mesh.indices.size());
        indices += chunk.mesh.indices.size();
        vertices += chunk.mesh.vertices.size();
        REQUIRE(packed.vertices.size() == vertices);
        REQUIRE(packed.indices.size() == indices);
        for (std::size_t i = 0; i < draw.count; ++i) {
            const auto& before = chunk.mesh.vertices.at(chunk.mesh.indices.at(i));
            const auto& after = packed.vertices.at(packed.indices.at(draw.first + i));
            CHECK(after.position == before.position);
            CHECK(after.uv == before.uv);
            CHECK(after.normal == before.normal);
            CHECK(after.tangent == before.tangent);
        }
    }
}

TEST_CASE("Depth draws combine consecutive cells but never cross another mesh or skipped range",
          "[map]") {
    game::MapDraw draw{0, 15, 9};
    REQUIRE(draw.extend({0, 24, 6}));
    CHECK(draw.first == 15u);
    CHECK(draw.count == 15u);
    CHECK_FALSE(draw.extend({0, 36, 12}));
    CHECK_FALSE(draw.extend({1, 30, 12}));
    CHECK_FALSE(draw.extend({0, 0, 15}));
    CHECK(draw.first == 15u);
    CHECK(draw.count == 15u);
    REQUIRE(draw.extend({0, 30, 12}));
    CHECK(draw.count == 27u);
}

}  // namespace
