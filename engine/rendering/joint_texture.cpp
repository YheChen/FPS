#include "engine/rendering/joint_texture.h"

#include "engine/rendering/gl.h"

#include <algorithm>
#include <utility>

#include "engine/core/log.h"

namespace eng {

std::optional<JointTexture> JointTexture::create(std::size_t max_joints) {
    return atlas(1, max_joints);
}

std::optional<JointTexture> JointTexture::atlas(std::size_t matrices_per_row, std::size_t rows) {
    GLint max_size = 0;
    glGetIntegerv(GL_MAX_TEXTURE_SIZE, &max_size);
    const auto limit = static_cast<std::size_t>(max_size);
    if (rows == 0 || rows > limit || matrices_per_row == 0 || matrices_per_row > limit / 4) {
        log::error("Invalid joint texture dimensions ({} matrices × {} rows)", matrices_per_row,
                   rows);
        return std::nullopt;
    }

    JointTexture texture;
    texture.capacity_ = matrices_per_row * rows;
    texture.columns_ = matrices_per_row;

    glGenTextures(1, &texture.texture_);
    glBindTexture(GL_TEXTURE_2D, texture.texture_);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA32F, static_cast<GLsizei>(matrices_per_row * 4),
                 static_cast<GLsizei>(rows), 0, GL_RGBA, GL_FLOAT, nullptr);
    // NEAREST and no mips: the shader uses texelFetch, so no filtering is
    // involved. That also keeps this inside core WebGL 2, which does not
    // support linear filtering of float textures without an extension.
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glBindTexture(GL_TEXTURE_2D, 0);

    log::info("Joint texture: {} matrices per row, {} rows", matrices_per_row, rows);
    return texture;
}

JointTexture::~JointTexture() {
    if (texture_ != 0) {
        glDeleteTextures(1, &texture_);
    }
}

JointTexture::JointTexture(JointTexture&& other) noexcept
    : texture_(std::exchange(other.texture_, 0u)),
      capacity_(other.capacity_),
      columns_(other.columns_) {}

JointTexture& JointTexture::operator=(JointTexture&& other) noexcept {
    if (this != &other) {
        if (texture_ != 0) {
            glDeleteTextures(1, &texture_);
        }
        texture_ = std::exchange(other.texture_, 0u);
        capacity_ = other.capacity_;
        columns_ = other.columns_;
    }
    return *this;
}

void JointTexture::bind(std::uint32_t unit) const {
    glActiveTexture(GL_TEXTURE0 + unit);
    glBindTexture(GL_TEXTURE_2D, texture_);
}

void JointTexture::upload_and_bind(std::span<const glm::mat4> matrices, std::uint32_t unit) const {
    bind(unit);
    const auto rows = static_cast<GLsizei>(std::min(matrices.size(), capacity_) / columns_);
    if (!rows)
        return;
    // A mat4 is 16 contiguous floats in column-major order, which is exactly
    // four RGBA texels, so the matrices upload without any repacking.
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, static_cast<GLsizei>(columns_ * 4), rows, GL_RGBA,
                    GL_FLOAT, matrices.data());
}

}  // namespace eng
