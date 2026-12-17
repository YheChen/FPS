#pragma once

#include <array>
#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <glm/glm.hpp>

#include "engine/assets/gltf_loader.h"
#include "engine/physics/physics_world.h"
#include "engine/rendering/mesh_data.h"
#include "game/shared/map_markers.h"
#include "game/shared/protocol.h"

namespace game {
inline constexpr std::size_t kBoxMapBytes = 65536;
inline constexpr std::size_t kMaxBoxes = 400;
inline constexpr std::size_t kMaxBoxMarkers = 128;
inline constexpr std::size_t kBoxNameBytes = 48;
inline constexpr std::array<std::string_view, 7> kBoxMaterials{
    "mat_floor", "mat_wall", "mat_pillar", "mat_platform", "mat_launch", "mat_entry", "mat_exit"};

struct MapBox {
    std::string name;
    std::string material;
    glm::vec3 center{};
    glm::vec3 size{1};
    glm::vec3 rotation{};  // Degrees. Ry * Rx * Rz, then scale the unit box.
};

struct BoxMarker {
    std::string name;
    glm::vec3 position{};
    float yaw = 0;      // Degrees around -Y, as in gen_arena.py.
    glm::vec3 size{1};  // Only breakable markers carry dimensions.
};

struct BoxMap {
    std::string name;
    std::string author;
    std::vector<MatchMode> modes;
    std::vector<MapBox> boxes;
    std::vector<BoxMarker> markers;
};

bool valid_box_material(std::string_view name);
BoxMap starter_box_map();
std::string write_box_map(const BoxMap& map);
std::optional<BoxMap> read_box_map(std::string_view json, std::string& error);

// A draft can be read, saved and repaired before it passes validation.
// All paths into gameplay require a successful validation first.
std::vector<std::string> validate_box_map(const BoxMap& map, MapMarkers* markers = nullptr);
glm::mat4 box_transform(const MapBox& box);
void add_box_collision(eng::PhysicsWorld& world, const BoxMap& map);
std::vector<std::pair<eng::MeshData, glm::mat4>> box_meshes(const BoxMap& map);
std::vector<eng::GltfNode> box_marker_nodes(const BoxMap& map);
}  // namespace game
