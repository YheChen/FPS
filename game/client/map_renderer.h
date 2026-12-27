#pragma once

#include <optional>
#include <vector>

#include <glm/glm.hpp>

#include "engine/assets/gltf_loader.h"
#include "engine/rendering/gpu_mesh.h"
#include "engine/rendering/light.h"
#include "engine/rendering/shader.h"
#include "engine/rendering/sky.h"
#include "engine/rendering/texture.h"
#include "game/client/map_draws.h"

namespace game {

// All chunks are world-space and share one identity transform. Keep movable
// actors out of the static batches, including during replay and map rotation.
class MapRenderer {
public:
    // Call before loading the map when collecting comparison timings.
    void set_baseline(bool enabled) { baseline_ = enabled; }
    glm::mat4 load(const eng::GltfModel& model, eng::Sky::Params& sky);
    // Render opaque and cutout depth from the sun or the camera. Only the
    // sun pass has front-face culling enabled on entry.
    int depth(const eng::Shader& shader, const eng::Shader& masked, const glm::mat4& depth_matrix,
              const eng::Texture2D& white, bool cull_front);
    int opaque(const eng::Shader& shader, const std::optional<eng::Shader>& cutout,
               const glm::mat4& view_projection, const glm::vec3& camera,
               const eng::Texture2D& white, const eng::Texture2D& flat);
    int glass(const eng::Shader& shader, const eng::Texture2D& white,
              const eng::Texture2D& flat) const;

private:
    struct Batch {
        MapDraw range;
        eng::Bounds bounds;
        eng::GltfMaterial material;
        bool visible = false;
    };
    bool baseline_ = false;
    std::optional<glm::mat4> last_view_;
    std::vector<eng::GpuMesh> meshes_;
    std::vector<Batch> batches_;
    std::vector<const Batch*> masked_;
    std::vector<const Batch*> transparent_;
    std::vector<eng::Texture2D> textures_;
    const eng::Texture2D& texture(int index, const eng::Texture2D& fallback) const;
    void prepare_camera(const glm::mat4& view_projection);
    void submit(const MapDraw& range) const;
    void draw(const Batch& batch, const eng::Shader& shader, const eng::Texture2D& white,
              const eng::Texture2D& flat, const eng::GltfMaterial* previous = nullptr) const;
};

void bind_lighting(const eng::Shader& shader, const eng::GltfModel& arena, glm::vec3 camera);

}  // namespace game
