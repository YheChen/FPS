#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <string_view>
#include <vector>

#include <glm/glm.hpp>

#include "engine/animation/skeleton.h"
#include "engine/assets/asset_cache.h"
#include "engine/rendering/gpu_mesh.h"
#include "engine/rendering/joint_texture.h"
#include "engine/rendering/shader.h"
#include "engine/rendering/texture.h"
#include "game/client/horde_batch.h"
#include "game/client/zombie_tracks.h"

namespace game {

// All kinds share a mesh and a palette texture. One instanced draw can
// therefore carry every kind, even with different sizes and animations.
class ZombieRenderer {
public:
    static std::optional<ZombieRenderer> create(eng::AssetCache& assets);
    bool load_lighting(std::string_view fragment);

    void begin(const glm::mat4& view_projection, glm::vec3 eye, float seconds);
    void submit(const ZombiePose& pose);
    void upload();

    std::size_t size() const { return batch_.size(); }
    int draw_depth(const glm::mat4& projection, bool shadow) const;
    const eng::Shader& lit_shader() const { return *lit_; }
    // The caller has bound lit_shader() and supplied the map's lighting.
    int draw_lit() const;

private:
    ZombieRenderer(eng::Skeleton skeleton, std::vector<eng::AnimationClip> clips, eng::GpuMesh mesh,
                   eng::Texture2D palette, eng::JointTexture atlas, eng::Shader depth);
    eng::Skeleton skeleton_;
    std::vector<eng::AnimationClip> clips_;
    eng::GpuMesh mesh_;
    eng::Texture2D palette_;
    eng::JointTexture atlas_;
    eng::Shader depth_;
    std::optional<eng::Shader> lit_;
    HordeBatch batch_;
    eng::Pose scratch_;
    struct Skin {
        const eng::AnimationClip* clip = nullptr;
        float next_sample = 0;
        bool seen = false;
        std::vector<glm::mat4> matrices;
    };
    std::map<std::uint16_t, Skin> skins_;
    glm::mat4 view_projection_{1.0f};
    glm::vec3 eye_{0};
    float seconds_ = 0.0f;
};

}  // namespace game
