#include "engine/assets/gltf_loader.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <format>
#include <fstream>
#include <initializer_list>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <glm/glm.hpp>

#include "engine/animation/skeleton.h"
#include "engine/assets/asset_cache.h"
#include "engine/assets/paths.h"
#include "engine/assets/surface.h"
#include "game/shared/attachments.h"
#include "game/shared/map_markers.h"
#include "game/shared/protocol.h"
#include "game/shared/weapon.h"
#include "tests/server/temp_dir.h"

namespace {

const eng::GltfModel* load_arena() {
    static eng::AssetCache cache{*eng::find_assets_root()};
    return cache.model("maps/arena01.glb");
}

std::span<const std::uint8_t> gltf_bytes(std::string_view text) {
    return {reinterpret_cast<const std::uint8_t*>(text.data()), text.size()};
}

TEST_CASE("the horde uses one textured skin and six playable clips", "[gltf][zombies]") {
    const auto root = eng::find_assets_root();
    REQUIRE(root);
    eng::AssetCache cache{*root};
    const auto* model = cache.model("models/zombie/zombie.glb");
    REQUIRE(model);
    REQUIRE(model->skins.size() == 1);
    REQUIRE(model->meshes.size() == 1);
    REQUIRE(model->meshes.front().primitives.size() == 1);
    const auto& part = model->meshes.front().primitives.front();
    REQUIRE(part.material == 0);
    REQUIRE(model->materials.size() == 1);
    REQUIRE(model->materials.front().base_color_image == 0);
    REQUIRE(model->images.size() == 1);
    CHECK(model->images.front().valid());

    const auto rig = eng::Skeleton::from_gltf(*model, model->skins.front());
    REQUIRE(rig);
    REQUIRE(rig->joint_count() <= 32);
    const auto& vertices = part.mesh.vertices;
    REQUIRE_FALSE(vertices.empty());
    CHECK(vertices.size() <= 1500);
    CHECK(part.mesh.indices.size() <= 2000 * 3);
    // The fast skinning path can stop reading influences at the first zero.
    REQUIRE(std::all_of(vertices.begin(), vertices.end(), [&](const eng::Vertex& v) {
        return v.weights.x >= v.weights.y && v.weights.y >= v.weights.z &&
               v.weights.z >= v.weights.w && v.weights.w >= 0.0f &&
               std::abs(glm::dot(v.weights, glm::vec4{1.0f}) - 1.0f) < 0.0001f &&
               std::max({v.joints.x, v.joints.y, v.joints.z, v.joints.w}) < rig->joint_count();
    }));

    const auto clips = eng::build_clips(*model, *rig);
    REQUIRE(clips.size() == 6);
    for (const std::string_view name : {"walk", "run", "attack", "hit", "death", "climb"}) {
        CAPTURE(name);
        const auto* clip = eng::find_clip(clips, name);
        REQUIRE(clip);
        REQUIRE(clip->duration_seconds > 0.0f);
        REQUIRE_FALSE(clip->channels.empty());
        // Exercise the same skin matrices as the shaders. In particular a
        // missed FBX axis or unit conversion can still yield a valid GLB.
        eng::Pose pose;
        eng::sample_clip(*rig, *clip, clip->duration_seconds * (name == "death" ? 1.0f : 0.5f),
                         false, pose);
        std::vector<glm::mat4> matrices;
        eng::pose_to_joint_matrices(*rig, pose, matrices);
        float top = -10.0f;
        float front = 10.0f;
        for (const auto& v : vertices) {
            glm::vec4 p{0.0f};
            for (int i = 0; i < 4; ++i)
                p += v.weights[i] * (matrices[v.joints[i]] * glm::vec4{v.position, 1.0f});
            top = std::max(top, p.y);
            front = std::min(front, p.z);
        }
        if (name == "walk")
            CHECK(top == Catch::Approx(1.8f).margin(0.08f));
        if (name == "attack")
            CHECK(front < -0.8f);
        if (name == "death")
            CHECK(top < 0.9f);
        if (name == "climb") {
            // The server adds the metre-high arc through the window.
            CHECK(top > 0.85f);
            CHECK(top < 1.4f);
        }
    }
}

TEST_CASE("glTF reads the same binary arena from a file and an unaligned span", "[gltf][memory]") {
    const auto root = eng::find_assets_root();
    REQUIRE(root);
    const auto arena = eng::read_text_file(*root / "maps/arena01.glb");
    REQUIRE(arena);
    const auto* file = load_arena();
    REQUIRE(file);
    // Use a nonzero offset. The caller still owns the backing allocation.
    const std::string storage = "!" + *arena;
    const auto bytes = gltf_bytes(storage).subspan(1);
    for (bool decode : {false, true}) {
        const auto model = eng::load_gltf(bytes, decode);
        REQUIRE(model);
        CHECK(model->nodes.size() == file->nodes.size());
        REQUIRE(model->meshes.size() == file->meshes.size());
        REQUIRE_FALSE(model->meshes.empty());
        REQUIRE_FALSE(model->meshes.front().primitives.empty());
        REQUIRE_FALSE(file->meshes.front().primitives.empty());
        CHECK(model->meshes.front().primitives.front().mesh.indices ==
              file->meshes.front().primitives.front().mesh.indices);
        REQUIRE(model->images.size() == file->images.size());
        REQUIRE_FALSE(model->images.empty());
        CHECK(model->images.front().valid() == decode);
        if (decode)
            CHECK(model->images.front().pixels == file->images.front().pixels);
    }
    for (std::size_t i = 0; i < 20; ++i)
        CHECK_FALSE(eng::load_gltf(bytes.first(i)));
    CHECK_FALSE(eng::load_gltf(bytes.first(bytes.size() - 1)));
    auto invalid = *arena;
    invalid[12] = '\x01';  // GLB JSON length must be a multiple of four.
    CHECK_FALSE(eng::load_gltf(gltf_bytes(invalid)));
}

TEST_CASE("glTF memory loads reject file references even in headless mode", "[gltf][memory]") {
    const auto root = eng::find_assets_root();
    REQUIRE(root);
    const test::TempDir directory;
    const auto path = directory.file("scene.gltf");
    std::filesystem::copy_file(*root / "textures/metal.png", directory.file("texture.png"));
    std::ofstream(directory.file("data.bin"), std::ios::binary) << "abcd";
    for (const auto* text :
         {R"({"asset":{"version":"2.0"},"buffers":[{"byteLength":4,"uri":"data.bin"}]})",
          R"({"asset":{"version":"2.0"},"images":[{"uri":"texture.png"}]})"}) {
        std::ofstream(path) << text;
        const auto file = eng::load_gltf(path);
        REQUIRE(file);
        if (!file->images.empty())
            CHECK(file->images.front().valid());
        CHECK_FALSE(eng::load_gltf(gltf_bytes(text)));
        CHECK_FALSE(eng::load_gltf(gltf_bytes(text), false));
    }
}

TEST_CASE("glTF retains a placeholder for an unreadable texture", "[gltf]") {
    const test::TempDir directory;
    const auto path = directory.file("scene.gltf");
    std::ofstream(path) << R"({"asset":{"version":"2.0"},"images":[{"uri":"texture.png"}]})";
    std::ofstream(directory.file("texture.png"), std::ios::binary) << "unreadable";
    const auto file = eng::load_gltf(path);
    REQUIRE(file);
    REQUIRE(file->images.size() == 1);
    CHECK_FALSE(file->images.front().valid());
    CHECK(file->images.front().pixels.empty());
}

TEST_CASE("glTF layout rules do not apply to arbitrary extras", "[gltf][memory]") {
    constexpr auto text =
        R"({"asset":{"version":"2.0"},"nodes":[{"extras":{"count":"lots","data":[{"byteLength":"short"}]}}]})";
    REQUIRE(eng::load_gltf(gltf_bytes(text)));
}

#if defined(FPS_CORPUS_ROOT)
TEST_CASE("glTF triangle seed is an indexed model with an embedded buffer", "[gltf][memory]") {
    const auto path = std::filesystem::path{FPS_CORPUS_ROOT} / "seeds/gltf/triangle.gltf";
    const auto seed = eng::read_text_file(path);
    REQUIRE(seed);
    const auto model = eng::load_gltf(gltf_bytes(*seed));
    REQUIRE(model);
    REQUIRE(model->meshes.size() == 1);
    REQUIRE(model->meshes.front().primitives.size() == 1);
    const auto& mesh = model->meshes.front().primitives.front().mesh;
    REQUIRE(mesh.vertices.size() == 3);
    CHECK(mesh.vertices[1].position == glm::vec3(1, 0, 0));
    CHECK(mesh.vertices[2].position == glm::vec3(0, 1, 0));
    CHECK(mesh.indices == std::vector<std::uint32_t>{0, 1, 2});

    const auto reject = [&](std::string_view before, std::string_view after) {
        auto text = *seed;
        const auto at = text.find(before);
        REQUIRE(at != text.npos);
        text.replace(at, before.size(), after);
        CHECK_FALSE(eng::load_gltf(gltf_bytes(text)));
    };
    reject(R"("byteLength":42)", R"("byteLength":16777217)");
    reject(R"("byteLength":42)", R"("byteLength":43)");
    reject(R"("byteLength":36)", R"("byteLength":35)");
    reject(R"("byteOffset":36)", R"("byteOffset":35)");
    reject(R"("byteOffset":36)", R"("byteOffset":-1)");
    reject(R"("count":3)", R"("count":0)");
    reject(R"("count":3)", R"("count":3.5)");
    reject(R"("count":3)", R"("count":2147483647)");
    reject(R"("count":3)", R"("count":3,"count":3)");
    reject(R"("bufferView":0,)", "");
    reject(R"("VEC3")", R"("VEC2")");
    reject(R"("byteLength":36)", R"("byteLength":36,"byteStride":3)");
    reject(R"("byteLength":36)", R"("byteLength":36,"byteStride":4294967295)");
    reject(R"("nodes":[{"mesh":0}])", R"("nodes":[{"children":[0]}])");
}
#endif

TEST_CASE("arena01.glb loads with expected structure", "[gltf]") {
    const eng::GltfModel* model = load_arena();
    REQUIRE(model != nullptr);

    // One mesh per box (so UVs can be scaled to each box's world size),
    // plus 16 spawns, 10 objective markers and 8 pickups.
    CHECK(model->materials.size() == 5);
    CHECK(model->meshes.size() == 14);
    CHECK(model->nodes.size() == 48);

    // Every mesh is an indexed cube: 24 vertices, 36 indices, valid indices.
    for (const eng::GltfMesh& mesh : model->meshes) {
        REQUIRE(mesh.primitives.size() == 1);
        const eng::MeshData& data = mesh.primitives[0].mesh;
        CHECK(data.vertices.size() == 24);
        CHECK(data.indices.size() == 36);
        for (const std::uint32_t index : data.indices) {
            CHECK(index < data.vertices.size());
        }
        CHECK(mesh.primitives[0].material >= 0);
    }
}

// Counting nodes proves a file parsed. These are the properties that decide
// whether a map can actually be HOSTED, and they are checked for every map
// rather than for one -- a second map is only worth having if adding a third
// is a data change, and that is only true if the invariants are enforced
// somewhere other than in whoever wrote the layout's head.
TEST_CASE("every shipped map satisfies what the server relies on", "[gltf]") {
    static eng::AssetCache cache{*eng::find_assets_root()};

    for (const char* name :
         {"maps/arena01.glb", "maps/arena02.glb", "maps/arena03.glb", "maps/arena04.glb"}) {
        CAPTURE(name);
        const eng::GltfModel* model = cache.model(name);
        REQUIRE(model != nullptr);

        std::string error;
        const auto markers = game::parse_map_markers(model->nodes, error);
        INFO(error);
        REQUIRE(markers);
        const auto& spawns = markers->spawns;
        std::size_t collision_primitives = 0;
        glm::vec3 lo{1e9f};
        glm::vec3 hi{-1e9f};
        for (const eng::GltfNode& node : model->nodes) {
            if (node.mesh < 0) {
                continue;
            }
            for (const eng::GltfPrimitive& primitive :
                 model->meshes[static_cast<std::size_t>(node.mesh)].primitives) {
                ++collision_primitives;
                for (const eng::Vertex& vertex : primitive.mesh.vertices) {
                    const glm::vec3 world =
                        glm::vec3(node.transform * glm::vec4(vertex.position, 1.0f));
                    lo = glm::min(lo, world);
                    hi = glm::max(hi, world);
                }
            }
        }

        // Each side can field a full team. Either side can use a midfield start.
        REQUIRE(spawns.size() == game::kMaxPlayers);
        REQUIRE(markers->flags_present.all());
        const auto& bases = markers->objectives.bases;
        for (std::size_t side = 0; side < bases.size(); ++side) {
            CAPTURE(side);
            const auto starts = std::count_if(spawns.begin(), spawns.end(), [&](const auto& spawn) {
                return glm::distance(spawn, bases[side]) <= glm::distance(spawn, bases[1 - side]);
            });
            CHECK(starts >= game::kMaxPlayers / 2);
        }
        // Geometry is what the server turns into collision; a map with none
        // is a void players fall through forever.
        CHECK(collision_primitives > 0);

        for (const glm::vec3& spawn : spawns) {
            CAPTURE(spawn.x, spawn.y, spawn.z);
            // Floor top is y = 0 by convention, so a spawn at or below it
            // starts the player embedded in the floor.
            CHECK(spawn.y > 0.0f);
            // Strictly inside the geometry's extent in the ground plane. A
            // spawn outside the walls is a player who falls out of the world
            // on the first tick, and there is no kill volume to catch them.
            CHECK(spawn.x > lo.x);
            CHECK(spawn.x < hi.x);
            CHECK(spawn.z > lo.z);
            CHECK(spawn.z < hi.z);
        }
    }
}

// The marker rules are inferred from the same melee and zoom settings as
// the client. Guns also need the shared atlas and named skin channels.
TEST_CASE("every allowed attachment has a model and the correct eye or muzzle marker",
          "[gltf][attachments]") {
    const auto root = eng::find_assets_root();
    REQUIRE(root);
    eng::AssetCache assets{*root};
    const auto* model = assets.model("models/attachments.glb");
    REQUIRE(model);
    const auto find = [](const auto& source, std::string_view name) {
        return std::ranges::find(source.nodes, name, &eng::GltfNode::name);
    };
    for (std::uint8_t slot = 0; slot < game::kMaxWeapons; ++slot) {
        const auto* gun = assets.model(std::format("weapons/{}.glb", game::kWeaponNames[slot]));
        REQUIRE(gun);
        for (const auto part : game::kAttachmentChoices) {
            if (part == game::Attachment::None)
                continue;
            const auto key = std::format("{}_{}", game::kWeaponNames[slot], static_cast<int>(part));
            CAPTURE(key);
            const auto node = find(*model, key);
            const auto allowed = game::attachment_allowed(slot, part);
            REQUIRE((node != model->nodes.end()) == allowed);
            if (!allowed)
                continue;
            const auto index = static_cast<std::size_t>(node->mesh);
            REQUIRE(index < model->meshes.size());
            REQUIRE_FALSE(model->meshes[index].primitives.empty());
            const auto marker = find(*model, key + "_marker");
            const auto socket = game::attachment_spec(part).socket;
            if (socket == game::Socket::Optic) {
                const auto sight = find(*gun, "sight");
                REQUIRE(sight != gun->nodes.end());
                REQUIRE(marker != model->nodes.end());
                const auto eye = marker->translation;
                CHECK(eye.x == 0.0f);
                CHECK(eye.y > sight->translation.y);
                CHECK(eye.y == node->translation.y);
                CHECK(eye.z == sight->translation.z);
            } else if (socket == game::Socket::Muzzle) {
                const auto muzzle = find(*gun, "muzzle");
                REQUIRE(muzzle != gun->nodes.end());
                REQUIRE(marker != model->nodes.end());
                CHECK(node->translation == muzzle->translation);
                CHECK(marker->translation.x == 0.0f);
                CHECK(marker->translation.y == muzzle->translation.y);
                CHECK(marker->translation.z < muzzle->translation.z);
                for (const auto& primitive : model->meshes[index].primitives)
                    CHECK(std::ranges::all_of(primitive.mesh.vertices, [&](const auto& v) {
                        return v.position.z + node->translation.z > marker->translation.z;
                    }));
            } else {
                CHECK(marker == model->nodes.end());
            }
        }
    }
}

TEST_CASE("every shipped weapon satisfies what the viewmodel relies on", "[gltf]") {
    static eng::AssetCache cache{*eng::find_assets_root()};
    const auto assets_root = eng::find_assets_root();
    REQUIRE(assets_root.has_value());

    for (const auto& name : game::kWeaponNames) {
        CAPTURE(name);
        const auto config_text =
            eng::read_text_file(*assets_root / "weapons" / (std::string(name) + ".cfg"));
        REQUIRE(config_text.has_value());
        const auto config = game::parse_weapon_config(*config_text);
        REQUIRE(config.has_value());

        const eng::GltfModel* model = cache.model("weapons/" + std::string(name) + ".glb");
        REQUIRE(model != nullptr);

        std::optional<glm::vec3> muzzle;
        std::optional<glm::vec3> sight;
        glm::vec3 lo{1e9f};
        glm::vec3 hi{-1e9f};
        std::size_t triangles = 0;
        for (const eng::GltfNode& node : model->nodes) {
            if (node.mesh < 0) {
                if (node.name == "muzzle") {
                    muzzle = glm::vec3(node.transform[3]);
                } else if (node.name == "sight") {
                    sight = glm::vec3(node.transform[3]);
                }
                continue;
            }
            for (const eng::GltfPrimitive& primitive :
                 model->meshes[static_cast<std::size_t>(node.mesh)].primitives) {
                triangles += primitive.mesh.indices.size() / 3;
                REQUIRE(primitive.material >= 0);
                const auto& material =
                    model->materials[static_cast<std::size_t>(primitive.material)];
                CHECK(material.name.starts_with("mat_gun_"));
                CHECK(material.base_color_image == (config->melee ? -1 : 0));
                for (const eng::Vertex& vertex : primitive.mesh.vertices) {
                    const glm::vec3 local =
                        glm::vec3(node.transform * glm::vec4(vertex.position, 1.0f));
                    lo = glm::min(lo, local);
                    hi = glm::max(hi, local);
                }
            }
        }
        // Both the viewmodel and the hand joint use the grip as the origin.
        CHECK(lo.x <= 0.0f);
        CHECK(hi.x >= 0.0f);
        CHECK(lo.y <= 0.0f);
        CHECK(hi.y >= 0.0f);
        CHECK(lo.z <= 0.0f);
        CHECK(hi.z >= 0.0f);

        if (config->melee) {
            CHECK(triangles >= 60);
            CHECK(model->images.empty());
            // A knife with a muzzle node would spit fire out of its blade,
            // and one with a sight node would swing up to the eye when aimed.
            CHECK_FALSE(muzzle.has_value());
            CHECK_FALSE(sight.has_value());
            continue;
        }

        // All seven kit models share one decoded atlas per file. Their
        // geometry exceeds even the most detailed of the old box guns.
        REQUIRE(model->images.size() == 1);
        CHECK(model->images.front().valid());
        CHECK(triangles > 240);

        // Which guns carry irons is not a list: it is the SAME rule the client
        // draws with. A weapon that more than halves the FOV is looked
        // through, so its model is hidden at full zoom and it needs no sight
        // line; everything else is looked along and had better have one, or
        // aiming it moves nothing.
        if (config->ads_fov_scale > 0.5f) {
            REQUIRE(sight.has_value());
            // The eye goes here, so it has to be BEHIND the grip (+Z is toward
            // the shooter) and behind the muzzle it is looking past. A sign
            // error puts the camera out past the barrel: an empty screen that
            // reads as "aiming is broken" rather than "one number is negated".
            CHECK(sight->z > hi.z);
            // Dead centre, or the weapon aims off to one side of where the
            // bullets go -- the server's cone is built from the camera axis
            // and knows nothing about where the model ended up.
            CHECK(sight->x == Catch::Approx(0.0f).margin(1e-4f));
            // ...and level with the highest point on the whole weapon. The
            // camera looks straight down this line, so anything reaching above
            // it stands between the player and the target. Stating it against
            // the geometry's own maximum is what makes it a property of the
            // shipped asset rather than of the script that wrote it.
            CHECK(sight->y == Catch::Approx(hi.y).margin(1e-4f));
        } else {
            CHECK_FALSE(sight.has_value());
        }
        REQUIRE(muzzle.has_value());
        // Ahead of the entire mesh, so the additive flash is not born inside the
        // barrel and half depth-rejected by it -- but only just ahead, or it
        // detaches from the gun it is supposed to be leaving.
        CHECK(muzzle->z < lo.z);
        CHECK(muzzle->z > lo.z - 0.05f);
        // On the weapon's centreline and on the shared bore axis: the hold is
        // one offset for the arsenal, so a bore that moved per weapon would
        // move the barrel up and down the screen on every switch.
        CHECK(muzzle->x == Catch::Approx(0.0f).margin(1e-4f));
        CHECK(muzzle->y == Catch::Approx(0.105f).margin(1e-4f));
    }
}

TEST_CASE("kit metal reflects more sharply than matte walls", "[gltf][lighting]") {
    const auto root = eng::find_assets_root();
    REQUIRE(root);
    for (const auto* file : {"breakwater.glb", "coldstore.glb", "depot.glb", "drydock.glb",
                             "dust2.glb", "mirage.glb", "nuketown.glb", "twinspan.glb"}) {
        CAPTURE(file);
        const auto model = eng::load_gltf(*root / "maps" / file, false);
        REQUIRE(model);
        bool found_metal = false;
        bool found_matte = false;
        for (const auto& material : model->materials) {
            CAPTURE(material.name);
            if (material.surface == eng::Surface::Metal) {
                found_metal = true;
                CHECK(material.metallic > 0.5f);
                CHECK(material.metallic <= 1.0f);
                CHECK(material.roughness > 0.0f);
                CHECK(material.roughness < 0.5f);
            } else {
                found_matte = true;
                CHECK(material.metallic == 0.0f);
                CHECK(material.roughness >= 0.5f);
            }
        }
        CHECK(found_metal);
        CHECK(found_matte);
    }
}

TEST_CASE("arena materials reference decoded textures", "[gltf]") {
    const eng::GltfModel* model = load_arena();
    REQUIRE(model != nullptr);

    // An albedo and a normal map per material.
    REQUIRE(model->images.size() == 8);
    for (const eng::GltfImage& image : model->images) {
        CHECK(image.valid());
        CHECK(image.width == image.height);
        // RGBA8, tightly packed.
        CHECK(image.pixels.size() ==
              static_cast<std::size_t>(image.width) * static_cast<std::size_t>(image.height) * 4);
    }

    for (const eng::GltfMaterial& material : model->materials) {
        CAPTURE(material.name);
        REQUIRE(material.base_color_image >= 0);
        CHECK(static_cast<std::size_t>(material.base_color_image) < model->images.size());
        CHECK(material.roughness > 0.0f);

        // Every arena material is normal-mapped, and never by the same image
        // it uses for albedo: the two are uploaded with different sRGB
        // settings, so sharing one would have to be wrong for one of them.
        REQUIRE(material.normal_image >= 0);
        CHECK(static_cast<std::size_t>(material.normal_image) < model->images.size());
        CHECK(material.normal_image != material.base_color_image);
        CHECK(material.normal_scale == Catch::Approx(1.0f));

        // Normal maps ship at half the albedo's resolution to keep the
        // browser download down; if that ratio ever changes, the size budget
        // in tools/gen_textures.py changed with it.
        const eng::GltfImage& albedo =
            model->images[static_cast<std::size_t>(material.base_color_image)];
        const eng::GltfImage& normal =
            model->images[static_cast<std::size_t>(material.normal_image)];
        CHECK(albedo.width == 512);
        CHECK(normal.width == 256);
    }
}

TEST_CASE("arena geometry carries a usable tangent frame", "[gltf]") {
    const eng::GltfModel* model = load_arena();
    REQUIRE(model != nullptr);

    for (const eng::GltfMesh& mesh : model->meshes) {
        CAPTURE(mesh.name);
        for (const eng::GltfPrimitive& primitive : mesh.primitives) {
            for (const eng::Vertex& vertex : primitive.mesh.vertices) {
                // Unit length, perpendicular to the normal, and a handedness
                // of exactly +/-1: anything else and the shader's TBN is not
                // orthonormal, which shears the normal map.
                CHECK(glm::length(glm::vec3(vertex.tangent)) == Catch::Approx(1.0f));
                CHECK(glm::dot(glm::vec3(vertex.tangent), vertex.normal) ==
                      Catch::Approx(0.0f).margin(1e-5));
                CHECK(std::abs(vertex.tangent.w) == Catch::Approx(1.0f));
            }
        }
    }
}

TEST_CASE("arena UVs are scaled to world size so textures tile", "[gltf]") {
    const eng::GltfModel* model = load_arena();
    REQUIRE(model != nullptr);

    const eng::GltfNode* floor = nullptr;
    for (const eng::GltfNode& node : model->nodes) {
        if (node.name == "floor") {
            floor = &node;
        }
    }
    REQUIRE(floor != nullptr);
    REQUIRE(floor->mesh >= 0);

    // The floor is 40 m across at 0.5 texels/m, so its UVs must run well past
    // 1.0 — a plain 0..1 unwrap would stretch one texture over the whole map.
    const eng::MeshData& data =
        model->meshes[static_cast<std::size_t>(floor->mesh)].primitives[0].mesh;
    float max_u = 0.0f;
    for (const eng::Vertex& vertex : data.vertices) {
        max_u = std::max(max_u, vertex.uv.x);
    }
    CHECK(max_u == Catch::Approx(20.0f));
}

TEST_CASE("arena node transforms and markers are imported", "[gltf]") {
    const eng::GltfModel* model = load_arena();
    REQUIRE(model != nullptr);

    const eng::GltfNode* floor = nullptr;
    int spawn_count = 0;
    for (const eng::GltfNode& node : model->nodes) {
        if (node.name == "floor") {
            floor = &node;
        }
        if (node.name.starts_with("spawn_")) {
            CHECK(node.mesh == -1);  // markers have no geometry
            ++spawn_count;
        }
    }
    REQUIRE(floor != nullptr);
    CHECK(spawn_count == game::kMaxPlayers);

    // floor: translation (0,-0.5,0), scale (40,1,40).
    CHECK(floor->transform[3][1] == Catch::Approx(-0.5f));
    CHECK(floor->transform[0][0] == Catch::Approx(40.0f));
    CHECK(floor->transform[2][2] == Catch::Approx(40.0f));
    CHECK(floor->mesh >= 0);
}

TEST_CASE("image decoding can be skipped for headless loads", "[gltf]") {
    // This is how the dedicated server loads maps: it needs collision
    // geometry, never pixels.
    eng::AssetCache cache{*eng::find_assets_root(), /*decode_images=*/false};
    const eng::GltfModel* model = cache.model("maps/arena01.glb");
    REQUIRE(model != nullptr);

    // The slots survive so material image indices stay meaningful, but
    // nothing was decoded into them.
    REQUIRE(model->images.size() == 8);
    for (const eng::GltfImage& image : model->images) {
        CHECK_FALSE(image.valid());
        CHECK(image.pixels.empty());
    }
    CHECK(model->meshes.size() == 14);
    CHECK(model->materials.size() == 5);
}

TEST_CASE("asset cache returns the same pointer and rejects escapes", "[assets]") {
    eng::AssetCache cache{*eng::find_assets_root()};
    const eng::GltfModel* a = cache.model("maps/arena01.glb");
    const eng::GltfModel* b = cache.model("./maps//arena01.glb");  // same after normalize
    REQUIRE(a != nullptr);
    CHECK(a == b);

    CHECK(cache.model("../CMakeLists.txt") == nullptr);
    CHECK(cache.model("maps/does_not_exist.glb") == nullptr);
}

}  // namespace
