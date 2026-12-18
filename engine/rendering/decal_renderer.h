#pragma once

#include <cstdint>
#include <filesystem>
#include <optional>
#include <vector>

#include <glm/glm.hpp>

#include "engine/rendering/decal_pool.h"
#include "engine/rendering/shader.h"
#include "engine/rendering/texture.h"

namespace eng {

// Draw after the opaque scene, before smoke and particles.
class DecalRenderer {
public:
    static std::optional<DecalRenderer> create(const std::filesystem::path& atlas);
    ~DecalRenderer();
    DecalRenderer(DecalRenderer&& other) noexcept;
    DecalRenderer& operator=(DecalRenderer&& other) noexcept;
    DecalRenderer(const DecalRenderer&) = delete;
    DecalRenderer& operator=(const DecalRenderer&) = delete;

    void draw(const DecalPool& pool, const glm::mat4& view_projection);
    // Borrowed by ImGui for atlas previews.
    std::uint32_t atlas_id() const { return atlas_.id(); }

private:
    DecalRenderer(Shader shader, Texture2D atlas);
    struct Vertex {
        glm::vec3 position;
        glm::vec2 uv;
        float opacity;
    };

    Shader shader_;
    Texture2D atlas_;
    std::uint32_t vao_ = 0;
    std::uint32_t vbo_ = 0;
    std::vector<Vertex> vertices_;
};

}  // namespace eng
