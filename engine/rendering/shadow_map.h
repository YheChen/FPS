#pragma once

#include <cstdint>
#include <optional>

namespace eng {

// Depth-only atlas for directional shadows. Each cascade occupies one
// quadrant. Low uses the bottom row and High uses both rows.
// Move-only, RAII.
//
// The depth texture is created with comparison sampling enabled, so shaders
// sample it as a `sampler2DShadow` and get filtered in/out results directly
// from the hardware rather than comparing depths by hand.
class ShadowMap {
public:
    // `resolution` is the side length in texels. Returns nullopt (logged)
    // if the framebuffer does not come out complete.
    static std::optional<ShadowMap> create(int resolution);

    ~ShadowMap();
    ShadowMap(ShadowMap&& other) noexcept;
    ShadowMap& operator=(ShadowMap&& other) noexcept;
    ShadowMap(const ShadowMap&) = delete;
    ShadowMap& operator=(const ShadowMap&) = delete;

    // Bind and clear the entire atlas once, then select a viewport for
    // each cascade in row-major order starting at the lower left.
    void begin_depth_pass() const;
    void select_tile(int index) const;

    // Restores the default framebuffer and the given viewport.
    void end_depth_pass(int viewport_width, int viewport_height) const;

    void bind_depth(std::uint32_t unit) const;

    int resolution() const { return resolution_; }
    int tile_resolution() const { return resolution_ / 2; }

private:
    ShadowMap() = default;

    std::uint32_t framebuffer_ = 0;
    std::uint32_t depth_texture_ = 0;
    int resolution_ = 0;
};

}  // namespace eng
