#include "engine/rendering/decal_renderer.h"

#include <stb_image.h>

#include <array>
#include <cstddef>
#include <memory>
#include <string>
#include <string_view>
#include <utility>

#include "engine/core/log.h"
#include "engine/rendering/gl.h"

namespace eng {
namespace {

constexpr std::string_view kVertexSource = R"(
layout(location = 0) in vec3 a_position;
layout(location = 1) in vec2 a_uv;
layout(location = 2) in float a_opacity;
uniform mat4 u_view_projection;
out vec2 v_uv;
out float v_opacity;
void main() {
    gl_Position = u_view_projection * vec4(a_position, 1.0);
    v_uv = a_uv;
    v_opacity = a_opacity;
}
)";

constexpr std::string_view kFragmentSource = R"(
uniform sampler2D u_atlas;
in vec2 v_uv;
in float v_opacity;
out vec4 o_color;
void main() {
    vec4 color = texture(u_atlas, v_uv);
    o_color = vec4(color.rgb, color.a * v_opacity);
}
)";

constexpr std::array<glm::vec2, 6> kCorners{{
    {0, 0},
    {1, 0},
    {1, 1},
    {0, 0},
    {1, 1},
    {0, 1},
}};

}  // namespace

std::optional<DecalRenderer> DecalRenderer::create(const std::filesystem::path& atlas) {
    auto shader = Shader::create("decals", kVertexSource, kFragmentSource);
    if (!shader) {
        return std::nullopt;
    }
    int width = 0;
    int height = 0;
    const auto filename = atlas.string();
    std::unique_ptr<stbi_uc, decltype(&stbi_image_free)> pixels(
        stbi_load(filename.c_str(), &width, &height, nullptr, 4), stbi_image_free);
    if (!pixels) {
        log::error("Failed to load decal atlas '{}'", filename);
        return std::nullopt;
    }
    const auto count = static_cast<std::size_t>(width) * static_cast<std::size_t>(height) * 4;
    return DecalRenderer{std::move(*shader),
                         Texture2D::from_pixels(width, height, {pixels.get(), count}, true)};
}

DecalRenderer::DecalRenderer(Shader shader, Texture2D atlas)
    : shader_(std::move(shader)), atlas_(std::move(atlas)) {
    vertices_.reserve(DecalPool::kCapacity * kCorners.size());
    glGenVertexArrays(1, &vao_);
    glBindVertexArray(vao_);
    glGenBuffers(1, &vbo_);
    glBindBuffer(GL_ARRAY_BUFFER, vbo_);
    constexpr auto stride = static_cast<GLsizei>(sizeof(Vertex));
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, stride, nullptr);
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, stride,
                          reinterpret_cast<void*>(offsetof(Vertex, uv)));
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(2, 1, GL_FLOAT, GL_FALSE, stride,
                          reinterpret_cast<void*>(offsetof(Vertex, opacity)));
    glBindVertexArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
}

DecalRenderer::~DecalRenderer() {
    if (vao_) {
        glDeleteVertexArrays(1, &vao_);
    }
    if (vbo_) {
        glDeleteBuffers(1, &vbo_);
    }
}

DecalRenderer::DecalRenderer(DecalRenderer&& other) noexcept
    : shader_(std::move(other.shader_)),
      atlas_(std::move(other.atlas_)),
      vao_(std::exchange(other.vao_, 0u)),
      vbo_(std::exchange(other.vbo_, 0u)),
      vertices_(std::move(other.vertices_)) {}

DecalRenderer& DecalRenderer::operator=(DecalRenderer&& other) noexcept {
    if (this != &other) {
        std::swap(vao_, other.vao_);
        std::swap(vbo_, other.vbo_);
        shader_ = std::move(other.shader_);
        atlas_ = std::move(other.atlas_);
        vertices_ = std::move(other.vertices_);
    }
    return *this;
}

void DecalRenderer::draw(const DecalPool& pool, const glm::mat4& view_projection) {
    if (pool.alive() == 0) {
        return;
    }
    vertices_.clear();
    for (std::size_t i = 0; i < pool.alive(); ++i) {
        const auto& mark = pool[i];
        for (const auto& corner : kCorners) {
            const glm::vec3 offset = mark.right * (corner.x - 0.5f) + mark.up * (corner.y - 0.5f);
            // stb reads top row first. Flip V inside each quarter of the atlas.
            const glm::vec2 uv = mark.atlas_origin + 0.5f * glm::vec2{corner.x, 1.0f - corner.y};
            vertices_.push_back({mark.position + offset, uv, mark.opacity()});
        }
    }
    glBindBuffer(GL_ARRAY_BUFFER, vbo_);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(vertices_.size() * sizeof(Vertex)),
                 vertices_.data(), GL_STREAM_DRAW);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    shader_.bind();
    shader_.set_mat4("u_view_projection", view_projection);
    shader_.set_int("u_atlas", 0);
    atlas_.bind(0);

    // A slope-aware depth bias keeps even grazing hits above their wall without
    // leaving a gap at the edge. Subsequent marks still test against the map.
    glEnable(GL_POLYGON_OFFSET_FILL);
    glPolygonOffset(-1.0f, -2.0f);
    glDepthMask(GL_FALSE);
    glEnable(GL_CULL_FACE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    glBindVertexArray(vao_);
    glDrawArrays(GL_TRIANGLES, 0, static_cast<GLsizei>(vertices_.size()));
    glBindVertexArray(0);
    glDisable(GL_BLEND);
    glDisable(GL_CULL_FACE);
    glDepthMask(GL_TRUE);
    glDisable(GL_POLYGON_OFFSET_FILL);
}

}  // namespace eng
