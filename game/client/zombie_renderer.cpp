#include "game/client/zombie_renderer.h"

#include <glm/gtc/matrix_transform.hpp>

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "engine/animation/skeleton.h"
#include "engine/assets/asset_cache.h"
#include "engine/core/log.h"
#include "engine/rendering/gpu_mesh.h"
#include "engine/rendering/joint_texture.h"
#include "engine/rendering/shader.h"
#include "engine/rendering/texture.h"
#include "game/client/horde_batch.h"
#include "game/client/zombie_animation.h"
#include "game/client/zombie_tracks.h"
#include "game/shared/zombies.h"

namespace game {

namespace {

// The first two matrices of a row carry model, normal and tint. The rig's
// palette follows. Avoid texture reads for unused skin influences.
static_assert(HordeBatch::kHeader == 2);
constexpr auto kVertex = R"(
layout(location = 0) in vec3 a_position;
layout(location = 3) in uvec4 a_joints;
layout(location = 4) in vec4 a_weights;
uniform sampler2D u_joint_texture;
uniform mat4 u_view_projection;
flat out vec4 v_skin;
#ifndef DEPTH
layout(location = 1) in vec3 a_normal;
layout(location = 2) in vec2 a_uv;
layout(location = 5) in vec4 a_tangent;
out vec3 v_world_pos;
out vec3 v_normal;
out vec2 v_uv;
out vec4 v_tangent;
#endif

mat4 matrix_at(int column) {
    int row = gl_InstanceID;
    return mat4(texelFetch(u_joint_texture, ivec2(column, row), 0),
                texelFetch(u_joint_texture, ivec2(column + 1, row), 0),
                texelFetch(u_joint_texture, ivec2(column + 2, row), 0),
                texelFetch(u_joint_texture, ivec2(column + 3, row), 0));
}
mat4 joint(uint index) {
    return matrix_at(8 + int(index) * 4);
}
void main() {
    mat4 skin = a_weights.x * joint(a_joints.x);
    if (a_weights.y > 0.0) skin += a_weights.y * joint(a_joints.y);
    if (a_weights.z > 0.0) skin += a_weights.z * joint(a_joints.z);
    if (a_weights.w > 0.0) skin += a_weights.w * joint(a_joints.w);
    skin /= max(dot(a_weights, vec4(1.0)), 0.00001);
    vec4 world = matrix_at(0) * (skin * vec4(a_position, 1.0));
    gl_Position = u_view_projection * world;
#ifdef DEPTH
    v_skin = texelFetch(u_joint_texture, ivec2(7, gl_InstanceID), 0);
#else
    mat4 appearance = matrix_at(4);
    v_skin = appearance[3];
    v_world_pos = world.xyz;
    v_normal = mat3(appearance) * (mat3(skin) * a_normal);
    v_tangent = vec4(mat3(appearance) * (mat3(skin) * a_tangent.xyz), a_tangent.w);
    v_uv = a_uv;
#endif
}
)";

// Ordered coverage works in opaque depth, shadow and lit passes without
// sorting bodies or enabling blending. Keep discard out of the arena shader.
constexpr auto kFade = R"(
#define HORDE
flat in vec4 v_skin;
void fade_body() {
    if (v_skin.a < 1.0) {
        ivec2 p = ivec2(gl_FragCoord.xy) & ivec2(3);
        int rank = ((p.x ^ p.y) & 1) * 8 + (p.y & 1) * 4
                 + ((p.x ^ p.y) & 2) + ((p.y & 2) >> 1);
        if (v_skin.a * 16.0 <= float(rank)) discard;
    }
}
)";
}  // namespace

ZombieRenderer::ZombieRenderer(eng::Skeleton skeleton, std::vector<eng::AnimationClip> clips,
                               eng::GpuMesh mesh, eng::Texture2D palette, eng::JointTexture atlas,
                               eng::Shader depth)
    : skeleton_(std::move(skeleton)),
      clips_(std::move(clips)),
      mesh_(std::move(mesh)),
      palette_(std::move(palette)),
      atlas_(std::move(atlas)),
      depth_(std::move(depth)),
      batch_(skeleton_.joint_count()) {}

std::optional<ZombieRenderer> ZombieRenderer::create(eng::AssetCache& assets) {
    const auto* model = assets.model("models/zombie/zombie.glb");
    if (!model || model->skins.size() != 1 || model->meshes.size() != 1 ||
        model->meshes.front().primitives.size() != 1)
        return std::nullopt;
    const auto& primitive = model->meshes.front().primitives.front();
    const auto material = static_cast<std::size_t>(primitive.material);
    if (material >= model->materials.size())
        return std::nullopt;
    const auto image = static_cast<std::size_t>(model->materials[material].base_color_image);
    if (image >= model->images.size() || !model->images[image].valid())
        return std::nullopt;
    const auto& pixels = model->images[image];

    auto rig = eng::Skeleton::from_gltf(*model, model->skins.front());
    if (!rig || !rig->joint_count() || rig->joint_count() > HordeBatch::kMaxJoints)
        return std::nullopt;
    auto clips = eng::build_clips(*model, *rig);
    for (const auto* name : {"walk", "run", "climb", "hit", "attack", "death"}) {
        if (!eng::find_clip(clips, name)) {
            eng::log::error("Zombie missing animation {}", name);
            return std::nullopt;
        }
    }
    auto atlas = eng::JointTexture::atlas(rig->joint_count() + HordeBatch::kHeader, kMaxZombies);
    auto depth = eng::Shader::create("horde depth", std::string{"#define DEPTH\n"} + kVertex,
                                     std::string{kFade} + "void main() { fade_body(); }");
    if (!atlas || !depth)
        return std::nullopt;
    return ZombieRenderer{
        std::move(*rig),
        std::move(clips),
        eng::GpuMesh::upload(primitive.mesh),
        eng::Texture2D::from_pixels(pixels.width, pixels.height, pixels.pixels, true),
        std::move(*atlas),
        std::move(*depth)};
}

bool ZombieRenderer::load_lighting(std::string_view fragment) {
    auto shader = eng::Shader::create("horde", kVertex, std::string{kFade} + std::string{fragment});
    if (!shader)
        return false;
    lit_ = std::move(shader);
    skins_.clear();
    return true;
}

void ZombieRenderer::begin(const glm::mat4& view_projection, glm::vec3 eye, float seconds) {
    batch_.clear();
    view_projection_ = view_projection;
    eye_ = eye;
    seconds_ = seconds;
    for (auto& entry : skins_)
        entry.second.seen = false;
}

void ZombieRenderer::submit(const ZombiePose& pose) {
    if (!visible_zombie(view_projection_, pose.feet, zombie_height(pose.kind)) ||
        size() == kMaxZombies)
        return;
    const auto animation = zombie_animation(pose, seconds_);
    if (animation.opacity <= 0)
        return;
    const auto* clip = eng::find_clip(clips_, animation.clip);
    if (!clip)
        return;
    const bool near_viewer = detailed_zombie(pose.feet, eye_);
    auto& skin = skins_[pose.serial];
    skin.seen = true;
    // Keep interpolated movement smooth at any distance. A clip change
    // (especially a new wind-up) always invalidates the cached pose.
    if (near_viewer || skin.clip != clip || seconds_ >= skin.next_sample) {
        skin.clip = clip;
        skin.next_sample = seconds_ + kZombieFarInterval;
        eng::sample_clip(skeleton_, *clip, animation.phase * clip->duration_seconds, false,
                         scratch_);
        eng::pose_to_joint_matrices(skeleton_, scratch_, skin.matrices);
    }
    auto model = glm::translate(glm::mat4{1.0f}, pose.feet);
    model = glm::rotate(model, -pose.yaw, glm::vec3{0, 1, 0});
    model = glm::rotate(model, -animation.lean, glm::vec3{1, 0, 0});
    model = glm::scale(model, animation.scale * (kZombieHeight / 1.8f));
    batch_.append(model, {animation.tint, animation.opacity}, skin.matrices, near_viewer);
}

void ZombieRenderer::upload() {
    std::erase_if(skins_, [](const auto& entry) { return !entry.second.seen; });
    if (size())
        atlas_.upload_and_bind(batch_.matrices(), 2);
}

int ZombieRenderer::draw_depth(const glm::mat4& projection, bool shadow) const {
    const auto count = shadow ? batch_.shadows() : size();
    if (!count)
        return 0;
    depth_.bind();
    depth_.set_mat4("u_view_projection", projection);
    depth_.set_int("u_joint_texture", 2);
    atlas_.bind(2);
    mesh_.draw_instanced(static_cast<std::uint32_t>(count));
    return 1;
}

int ZombieRenderer::draw_lit() const {
    lit_->set_int("u_joint_texture", 2);
    lit_->set_int("u_blend", 0);
    lit_->set_vec2("u_coverage", {1, 0});
    lit_->set_vec3("u_emissive", glm::vec3{0.0f});
    lit_->set_float("u_normal_strength", 0.0f);
    atlas_.bind(2);
    palette_.bind(0);
    mesh_.draw_instanced(static_cast<std::uint32_t>(size()));
    return 1;
}

}  // namespace game
