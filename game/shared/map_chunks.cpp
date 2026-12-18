#include "game/shared/map_chunks.h"

#include <cstddef>
#include <cstdint>
#include <initializer_list>
#include <limits>
#include <map>
#include <tuple>
#include <utility>
#include <vector>

#include "engine/assets/gltf_loader.h"
#include "game/shared/map_geometry.h"

namespace game {
namespace {

constexpr float kCellSize = 20.0f;
constexpr auto kUnused = std::numeric_limits<std::uint32_t>::max();

glm::vec3 unit_or(glm::vec3 direction, glm::vec3 fallback) {
    const float length = glm::length(direction);
    return length > 0.0f ? direction / length : fallback;
}

}  // namespace

std::vector<MapChunk> map_chunks(const eng::GltfModel& model) {
    std::vector<MapChunk> chunks;
    using Key = std::tuple<int, int, int, int>;  // material, cell x, y, z
    std::map<Key, std::size_t> batches;
    std::vector<eng::Vertex> transformed;
    std::vector<std::uint32_t> remap;
    for (const auto& node : model.nodes) {
        if (node.mesh < 0 || !map_node_role(node.name).visible)
            continue;

        const glm::mat3 linear{node.transform};
        const bool mirrored = glm::determinant(linear) < 0.0f;
        const float handedness = mirrored ? -1.0f : 1.0f;
        // Cofactors give the inverse transpose up to scale, and still work
        // for a pane flattened along one axis. Normalization removes the scale.
        const glm::mat3 normals = handedness * glm::mat3{glm::cross(linear[1], linear[2]),
                                                         glm::cross(linear[2], linear[0]),
                                                         glm::cross(linear[0], linear[1])};

        for (const auto& primitive : model.meshes[static_cast<std::size_t>(node.mesh)].primitives) {
            const auto& indices = primitive.mesh.indices;
            if (indices.empty())
                continue;

            // Several primitives can share a glTF vertex accessor. Copy only
            // the referenced vertices so each piece has tight bounds.
            eng::Bounds bounds;
            transformed.clear();
            remap.assign(primitive.mesh.vertices.size(), kUnused);
            for (const auto source : indices) {
                if (remap[source] != kUnused)
                    continue;
                remap[source] = static_cast<std::uint32_t>(transformed.size());
                auto vertex = primitive.mesh.vertices[source];
                vertex.position = glm::vec3{node.transform * glm::vec4{vertex.position, 1.0f}};
                vertex.normal = unit_or(normals * vertex.normal, vertex.normal);
                const auto tangent = unit_or(linear * glm::vec3{vertex.tangent}, glm::vec3{0.0f});
                vertex.tangent = {tangent, handedness * vertex.tangent.w};
                bounds.expand(vertex.position);
                transformed.push_back(vertex);
            }

            // Keep each piece intact, even across a cell boundary. Use its
            // actual bounds for culling and their centre for batching, since
            // several pieces can share a pivot.
            const int material = primitive.material;
            const bool blend =
                material >= 0 && model.materials[static_cast<std::size_t>(material)].alpha_mode ==
                                     eng::AlphaMode::Blend;
            std::size_t index = chunks.size();
            if (!blend) {
                const glm::ivec3 cell{glm::floor(bounds.center() / kCellSize)};
                const Key key{material, cell.x, cell.y, cell.z};
                index = batches.try_emplace(key, index).first->second;
            }
            if (index == chunks.size())
                chunks.emplace_back().material = material;

            auto& chunk = chunks[index];
            chunk.bounds.expand(bounds.min);
            chunk.bounds.expand(bounds.max);
            auto& mesh = chunk.mesh;
            const auto base = static_cast<std::uint32_t>(mesh.vertices.size());
            mesh.vertices.insert(mesh.vertices.end(), transformed.begin(), transformed.end());
            for (std::size_t i = 0; i + 2 < indices.size(); i += 3) {
                const auto a = base + remap[indices[i]];
                auto b = base + remap[indices[i + 1]];
                auto c = base + remap[indices[i + 2]];
                if (mirrored)
                    std::swap(b, c);
                mesh.indices.insert(mesh.indices.end(), {a, b, c});
            }
        }
    }
    return chunks;
}

bool in_view(const glm::mat4& view_projection, const eng::Bounds& bounds) {
    if (bounds.empty())
        return false;

    // Clip inequalities w +/- x,y,z >= 0 become world-space planes. Reject
    // only if even the most inward corner is outside a plane. This also keeps
    // large boxes that contain the camera but have no corner on screen.
    const glm::mat4 rows = glm::transpose(view_projection);
    const glm::vec4 center{bounds.center(), 1.0f};
    const glm::vec3 half = bounds.extent() * 0.5f;
    for (int axis = 0; axis < 3; ++axis) {
        for (const auto& plane : {rows[3] + rows[axis], rows[3] - rows[axis]}) {
            const float radius = glm::dot(glm::abs(glm::vec3{plane}), half);
            if (glm::dot(plane, center) + radius < 0.0f)
                return false;
        }
    }
    return true;
}

}  // namespace game
