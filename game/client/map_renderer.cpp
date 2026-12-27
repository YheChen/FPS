#include "game/client/map_renderer.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <string>

#include "engine/core/log.h"
#include "engine/rendering/gl.h"
#include "game/client/map_draws.h"
#include "game/shared/map_chunks.h"

namespace game {
namespace {

void static_geometry(const eng::Shader& shader) {
    shader.set_int("u_skinned", 0);
    shader.set_int("u_joint_texture", 2);
    shader.set_mat4("u_model", glm::mat4{1.0f});
}

glm::vec2 coverage(const eng::GltfMaterial& material) {
    return {material.base_color.a,
            material.alpha_mode == eng::AlphaMode::Mask ? material.alpha_cutoff : 0.0f};
}

}  // namespace

glm::mat4 MapRenderer::load(const eng::GltfModel& model, eng::Sky::Params& sky) {
    // Keep image indices stable. Only albedo is sRGB. glTF and stb agree
    // on row order, so leave the UV origin alone.
    std::vector<bool> is_normal_map(model.images.size(), false);
    for (const eng::GltfMaterial& material : model.materials) {
        if (material.normal_image >= 0 &&
            static_cast<std::size_t>(material.normal_image) < is_normal_map.size()) {
            is_normal_map[static_cast<std::size_t>(material.normal_image)] = true;
        }
    }
    textures_.clear();
    textures_.reserve(model.images.size());
    for (std::size_t i = 0; i < model.images.size(); ++i) {
        const eng::GltfImage& image = model.images[i];
        if (image.valid()) {
            textures_.push_back(eng::Texture2D::from_pixels(image.width, image.height, image.pixels,
                                                            !is_normal_map[i]));
        } else {
            eng::log::warn("Arena image '{}' has no pixels; using the missing-texture pattern",
                           image.name);
            textures_.push_back(eng::Texture2D::checkerboard(64, 8, {255, 0, 255}, {40, 40, 40}));
        }
    }

    masked_.clear();
    transparent_.clear();
    batches_.clear();
    meshes_.clear();
    last_view_.reset();
    eng::Bounds bounds;
    const auto chunks = map_chunks(model);
    std::size_t vertices = 0;
    std::size_t indices = 0;
    for (const auto& chunk : chunks) {
        vertices += chunk.mesh.vertices.size();
        indices += chunk.mesh.indices.size();
    }
    // A single GL draw takes a signed count. Fall back to the per-chunk
    // buffers if the entire map cannot be addressed in a single draw.
    const bool pack = !baseline_ && vertices <= std::numeric_limits<std::uint32_t>::max() &&
                      indices <= static_cast<std::size_t>(std::numeric_limits<std::int32_t>::max());
    eng::MeshData packed;
    if (pack) {
        packed.vertices.reserve(vertices);
        packed.indices.reserve(indices);
    }
    for (const auto& chunk : chunks) {
        bounds.expand(chunk.bounds.min);
        bounds.expand(chunk.bounds.max);
        const auto material = chunk.material < 0
                                  ? eng::GltfMaterial{}
                                  : model.materials[static_cast<std::size_t>(chunk.material)];
        MapDraw range;
        if (pack) {
            range = append_map_draw(packed, chunk.mesh);
        } else {
            range.mesh = meshes_.size();
            meshes_.push_back(eng::GpuMesh::upload(chunk.mesh));
            range.count = meshes_.back().index_count();
        }
        batches_.push_back({range, chunk.bounds, material});
    }
    if (!packed.indices.empty())
        meshes_.push_back(eng::GpuMesh::upload(packed));
    for (const auto& batch : batches_) {
        if (batch.material.alpha_mode == eng::AlphaMode::Mask)
            masked_.push_back(&batch);
    }
    eng::log::info("Map rendering: {} batches, {} lamps", batches_.size(), model.lamps.size());
    const auto& light = model.lighting;
    sky = {};
    sky.horizon_color = light.horizon_color;
    sky.zenith_color = light.zenith_color;
    sky.ground_color = light.ground_color;
    sky.sun_color = light.sky_sun_color;
    // Allow the character on the highest platform to cast a complete shadow.
    bounds.max.y += 2.5f;
    return eng::directional_light_view_projection(light.sun_direction, bounds);
}

const eng::Texture2D& MapRenderer::texture(int index, const eng::Texture2D& fallback) const {
    return index >= 0 && static_cast<std::size_t>(index) < textures_.size()
               ? textures_[static_cast<std::size_t>(index)]
               : fallback;
}

void MapRenderer::prepare_camera(const glm::mat4& view_projection) {
    // The AO prepass and lighting pass use the exact same projection.
    // Sun cascades test their own bounds, including offscreen casters.
    if (!baseline_ && last_view_ && *last_view_ == view_projection)
        return;
    for (auto& batch : batches_)
        batch.visible = in_view(view_projection, batch.bounds);
    last_view_ = view_projection;
}

void MapRenderer::submit(const MapDraw& range) const {
    meshes_[range.mesh].draw_range(range.first, range.count);
}

int MapRenderer::depth(const eng::Shader& shader, const eng::Shader& masked,
                       const glm::mat4& depth_matrix, const eng::Texture2D& white,
                       bool cull_front) {
    int calls = 0;
    static_geometry(shader);
    if (!cull_front)
        prepare_camera(depth_matrix);
    const auto visible = [&](const Batch& batch) {
        return cull_front ? in_view(depth_matrix, batch.bounds) : batch.visible;
    };
    MapDraw pending;
    for (const auto& batch : batches_) {
        if (batch.material.alpha_mode != eng::AlphaMode::Opaque || !visible(batch))
            continue;
        if (pending.count && pending.extend(batch.range))
            continue;
        if (pending.count) {
            submit(pending);
            ++calls;
        }
        pending = batch.range;
    }
    if (pending.count) {
        submit(pending);
        ++calls;
    }
    if (masked_.empty())
        return calls;
    masked.bind();
    static_geometry(masked);
    masked.set_mat4("u_light_view_projection", depth_matrix);
    masked.set_int("u_base_color", 0);
    // Fences are single sheets. Keep both sides for the sun and camera.
    if (cull_front)
        glDisable(GL_CULL_FACE);
    for (const auto* batch : masked_) {
        if (!visible(*batch))
            continue;
        texture(batch->material.base_color_image, white).bind(0);
        masked.set_vec2("u_coverage", coverage(batch->material));
        submit(batch->range);
        ++calls;
    }
    if (cull_front)
        glEnable(GL_CULL_FACE);
    shader.bind();
    return calls;
}

void MapRenderer::draw(const Batch& batch, const eng::Shader& shader, const eng::Texture2D& white,
                       const eng::Texture2D& flat, const eng::GltfMaterial* previous) const {
    const auto& m = batch.material;
    // Most kit surfaces change only the tint. Keep the state cache local
    // to one shader pass so a weapon or cutout draw cannot invalidate it.
    if (!previous || previous->base_color_image != m.base_color_image)
        texture(m.base_color_image, white).bind(0);
    if (!previous || previous->normal_image != m.normal_image)
        texture(m.normal_image, flat).bind(3);
    if (!previous || previous->normal_image != m.normal_image ||
        previous->normal_scale != m.normal_scale)
        shader.set_float("u_normal_strength", m.normal_image < 0 ? 0.0f : m.normal_scale);
    if (!previous || previous->base_color != m.base_color)
        shader.set_vec3("u_tint", glm::vec3{m.base_color});
    if (!previous || previous->emissive != m.emissive)
        shader.set_vec3("u_emissive", m.emissive);
    if (!previous || previous->metallic != m.metallic || previous->roughness != m.roughness)
        shader.set_vec2("u_metallic_roughness", {m.metallic, m.roughness});
    if (!previous || coverage(*previous) != coverage(m))
        shader.set_vec2("u_coverage", coverage(m));
    submit(batch.range);
}

int MapRenderer::opaque(const eng::Shader& shader, const std::optional<eng::Shader>& cutout,
                        const glm::mat4& view_projection, const glm::vec3& camera,
                        const eng::Texture2D& white, const eng::Texture2D& flat) {
    static_geometry(shader);
    shader.set_mat3("u_normal_matrix", glm::mat3{1.0f});
    shader.set_int("u_blend", 0);
    transparent_.clear();
    prepare_camera(view_projection);
    int calls = 0;
    const eng::GltfMaterial* previous = nullptr;
    for (const auto& batch : batches_) {
        if (batch.material.alpha_mode == eng::AlphaMode::Mask || !batch.visible)
            continue;
        if (batch.material.alpha_mode == eng::AlphaMode::Blend) {
            transparent_.push_back(&batch);
            continue;
        }
        draw(batch, shader, white, flat, previous);
        if (!baseline_)
            previous = &batch.material;
        ++calls;
    }
    if (cutout) {
        cutout->bind();
        static_geometry(*cutout);
        cutout->set_mat3("u_normal_matrix", glm::mat3{1.0f});
        cutout->set_int("u_blend", 0);
        for (const auto* batch : masked_) {
            if (batch->visible) {
                draw(*batch, *cutout, white, flat);
                ++calls;
            }
        }
        shader.bind();
    }
    // Preserve file order on a tie.
    const auto distance_squared = [&](const Batch* b) {
        const auto offset = b->bounds.center() - camera;
        return glm::dot(offset, offset);
    };
    std::stable_sort(transparent_.begin(), transparent_.end(), [&](const auto* a, const auto* b) {
        return distance_squared(a) > distance_squared(b);
    });
    return calls;
}

int MapRenderer::glass(const eng::Shader& shader, const eng::Texture2D& white,
                       const eng::Texture2D& flat) const {
    if (transparent_.empty())
        return 0;
    shader.bind();
    static_geometry(shader);
    shader.set_mat3("u_normal_matrix", glm::mat3{1.0f});
    shader.set_int("u_blend", 1);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glDepthMask(GL_FALSE);
    for (const auto* batch : transparent_)
        draw(*batch, shader, white, flat);
    glDepthMask(GL_TRUE);
    glDisable(GL_BLEND);
    shader.set_int("u_blend", 0);
    shader.set_vec3("u_emissive", glm::vec3{0.0f});
    shader.set_vec2("u_coverage", {1, 0});
    return static_cast<int>(transparent_.size());
}

void bind_lighting(const eng::Shader& shader, const eng::GltfModel& arena, glm::vec3 camera) {
    const auto& light = arena.lighting;
    shader.set_vec3("u_light_direction", glm::normalize(light.sun_direction));
    shader.set_vec3("u_light_color", light.sun_color * light.sun_intensity);
    shader.set_vec3("u_ambient", light.ambient);
    shader.set_vec3("u_fog_params", {light.fog_density, light.fog_start, light.fog_falloff});
    const auto lamps = eng::nearest_lamps(arena.lamps, camera);
    static_assert(eng::kMaxLamps == 8);  // GLSL array length
    for (std::size_t i = 0; i < lamps.size(); ++i) {
        const auto& lamp = lamps[i];
        const auto suffix = "[" + std::to_string(i) + "]";
        shader.set_vec4("u_lamp_position" + suffix, {lamp.position, lamp.range});
        shader.set_vec4("u_lamp_color" + suffix, {lamp.color * lamp.intensity, lamp.inner_cos});
        shader.set_vec4("u_lamp_direction" + suffix,
                        {lamp.direction, lamp.spot ? lamp.outer_cos : -2.0f});
    }
}

}  // namespace game
