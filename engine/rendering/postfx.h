#pragma once

#include <cstdint>
#include <optional>

#include <glm/glm.hpp>

#include "engine/rendering/render_target.h"
#include "engine/rendering/shader.h"

namespace eng {

// Post-processing chain: scene depth -> optional ambient occlusion -> HDR
// scene -> bloom -> tonemap -> FXAA -> screen.
//
// Usage per frame:
//     postfx.begin_scene(clear_color);
//     ... optionally draw opaque depth and call compute_ao() ...
//     postfx.bind_ao(unit);      // for ambient lighting only
//     ... draw the 3D world, particles, debug lines ...
//     postfx.resolve(settings);  // run the chain to the default framebuffer
//     ... draw the HUD / ImGui, which must NOT be tonemapped or blurred ...
//
// AO and its blur share their two half-resolution targets with bloom.
// resolve() consumes the lit scene and can safely overwrite AO from then on.
class PostFx {
public:
    struct Settings {
        bool bloom = true;
        bool fxaa = true;
        float exposure = 1.0f;
        float bloom_threshold = 1.0f;  // luminance where bloom starts
        float bloom_knee = 0.35f;      // width of the soft ramp, 0 = hard cut
        float bloom_intensity = 0.55f;
    };

    // The frame study can reproduce the M146 depth clear and filtered reads.
    static std::optional<PostFx> create(int width, int height, float render_scale = 1.0f,
                                        bool baseline = false);

    ~PostFx();
    PostFx(PostFx&& other) noexcept;
    PostFx& operator=(PostFx&& other) noexcept;
    PostFx(const PostFx&) = delete;
    PostFx& operator=(const PostFx&) = delete;

    // Width and height are drawable pixels. Only the scene targets are
    // scaled. Reallocate only when the resulting pixel dimensions change.
    bool resize(int width, int height, float render_scale = 1.0f);

    // Binds the HDR scene target, clears it, and re-enables the depth test
    // that resolve() turns off.
    void begin_scene(const glm::vec4& clear_color);

    // After the camera depth pass. Restores the scene target and viewport,
    // enables colour writes and keeps opaque depth, except in the baseline.
    // The matching lit pass must accept equal depth (GL_LEQUAL) and use
    // the same vertex transforms as the depth pass.
    void compute_ao(const glm::mat4& projection, bool high_quality);

    // Red is ambient visibility in [0, 1] until resolve(). The binding is
    // valid even if compute_ao() was skipped; ignore the sample in that case.
    void bind_ao(std::uint32_t unit) const;

    // Runs the chain into the default framebuffer, restoring the viewport to
    // the full drawable size for the HUD. Leaves depth test and blending disabled.
    void resolve(const Settings& settings);

    int width() const { return width_; }
    int height() const { return height_; }
    // False when RGBA16F was unavailable: the scene target clips at 1.0, so
    // bloom only picks up what the tonemap would have kept anyway.
    bool hdr() const;
    // Fullscreen passes since begin_scene(), including AO if enabled.
    int last_pass_count() const { return last_pass_count_; }

private:
    PostFx() = default;

    void draw_fullscreen() const;

    std::optional<RenderTarget> scene_;    // full res, HDR, with depth
    std::optional<RenderTarget> bloom_a_;  // half res, raw AO before resolve
    std::optional<RenderTarget> bloom_b_;  // half res, filtered AO before resolve
    std::optional<RenderTarget> ldr_;      // full res, RGBA8, tonemap output

    std::optional<Shader> ao_;
    std::optional<Shader> ao_blur_;
    std::optional<Shader> bright_;
    std::optional<Shader> blur_;
    std::optional<Shader> composite_;
    std::optional<Shader> fxaa_;

    std::uint32_t empty_vao_ = 0;  // core profile needs a VAO bound to draw
    glm::ivec2 drawable_{1, 1};
    int width_ = 0;
    int height_ = 0;
    int last_pass_count_ = 0;
    bool baseline_ = false;
};

}  // namespace eng
