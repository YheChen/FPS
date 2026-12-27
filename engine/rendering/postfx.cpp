#include "engine/rendering/postfx.h"

#include "engine/rendering/gl.h"

#include <algorithm>
#include <cmath>
#include <string>
#include <string_view>
#include <utility>

#include "engine/core/log.h"
#include "engine/rendering/postfx_math.h"

namespace eng {

namespace {

// One fullscreen triangle from gl_VertexID -- no vertex buffer, no index
// buffer. A triangle rather than a quad: it covers the screen in one
// primitive with no diagonal seam for the rasteriser to straddle.
constexpr std::string_view kFullscreenVertex = R"(
out vec2 v_uv;
void main() {
    vec2 corner = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2));
    v_uv = corner;
    gl_Position = vec4(corner * 2.0 - 1.0, 0.0, 1.0);
}
)";

// Draw one AO texel for each 2x2 block of scene pixels. Reconstructing a
// position at the exact depth texel centre matters on sloping surfaces,
// where a sub-pixel error would make the surface occlude itself.
constexpr std::string_view kAoFragment = R"(
uniform sampler2D u_depth;
uniform vec4 u_projection;  // perspective matrix entries xx, yy, zz, wz
uniform int u_taps;
out vec4 o_color;

vec3 view_position(ivec2 pixel, ivec2 size) {
    pixel = clamp(pixel, ivec2(0), size - 1);
    float depth = texelFetch(u_depth, pixel, 0).r;
    float distance_z = u_projection.w / (depth * 2.0 - 1.0 + u_projection.z);
    vec2 ndc = (vec2(pixel) + 0.5) * (2.0 / vec2(size)) - 1.0;
    return vec3(ndc / u_projection.xy, -1.0) * distance_z;
}

void main() {
    ivec2 size = textureSize(u_depth, 0);
    ivec2 pixel = min(ivec2(gl_FragCoord.xy) * 2 + 1, size - 1);
    if (texelFetch(u_depth, pixel, 0).r >= 1.0) {
        o_color = vec4(1.0);  // sky
        return;
    }
    vec3 p = view_position(pixel, size);

    // Prefer the neighbour on the same surface on each axis. Derivatives
    // across silhouettes would otherwise darken the edge of every pillar.
    vec3 left  = p - view_position(pixel - ivec2(1, 0), size);
    vec3 right = view_position(pixel + ivec2(1, 0), size) - p;
    vec3 down  = p - view_position(pixel - ivec2(0, 1), size);
    vec3 up    = view_position(pixel + ivec2(0, 1), size) - p;
    vec3 n = cross(abs(left.z) < abs(right.z) ? left : right,
                   abs(down.z) < abs(up.z) ? down : up);
    n *= inversesqrt(max(dot(n, n), 1e-24));  // a 1x1 canvas has no neighbours

    // A golden-angle spiral rotated by screen-space interleaved gradient
    // noise. Fixed across frames, so a stationary camera never shimmers.
    float angle = 6.2831853 * fract(52.9829189 * fract(dot(gl_FragCoord.xy,
                                                          vec2(0.06711056, 0.00583715))));
    vec2 direction = vec2(cos(angle), sin(angle));
    const mat2 turn = mat2(-0.737369, 0.675490, -0.675490, -0.737369);
    const float radius = 1.0;  // metres in view space
    vec2 radius_px = 0.5 * vec2(size) * u_projection.xy * (radius / -p.z);
    radius_px = min(radius_px, vec2(0.2 * float(size.y)));
    float occlusion = 0.0;
    for (int i = 0; i < u_taps; ++i) {
        float t = (float(i) + 0.5) / float(u_taps);
        ivec2 offset = ivec2(round(direction * radius_px * t));
        vec3 delta = view_position(pixel + offset, size) - p;
        float d2 = dot(delta, delta);
        // Reject points below the tangent plane and taper to zero at the
        // radius. A small angular bias rejects depth quantization noise.
        float cosine = dot(n, delta) * inversesqrt(max(d2, 1e-8));
        occlusion += max(cosine - 0.06, 0.0) * max(1.0 - d2 / (radius * radius), 0.0);
        direction = turn * direction;
    }
    float visibility = max(0.35, 1.0 - 2.6 * occlusion / float(u_taps));
    // Store whole and fractional metres separately for the bilateral pass,
    // including on the WebGL RGBA8 fallback. No second depth fetch per tap.
    float metres = min(-p.z, 255.0);
    o_color = vec4(visibility, floor(metres) / 255.0, fract(metres), 1.0);
}
)";

constexpr std::string_view kAoBlurFragment = R"(
uniform sampler2D u_source;
out vec4 o_color;

float metres(vec3 tap) { return round(tap.g * 255.0) + tap.b; }

void main() {
    ivec2 size = textureSize(u_source, 0);
    ivec2 pixel = ivec2(gl_FragCoord.xy);
    float depth = metres(texelFetch(u_source, pixel, 0).rgb);
    // A pixel covers more world space in the distance. Let the depth gate
    // widen there so the blur can still follow a sloping floor.
    float tolerance = 0.12 + 0.02 * depth;
    float sum = 0.0;
    float weights = 0.0;
    for (int y = -1; y <= 1; ++y) {
        for (int x = -1; x <= 1; ++x) {
            ivec2 q = clamp(pixel + ivec2(x, y), ivec2(0), size - 1);
            vec3 tap = texelFetch(u_source, q, 0).rgb;
            float spatial = float((2 - abs(x)) * (2 - abs(y)));
            float weight = spatial * (1.0 - smoothstep(0.0, tolerance, abs(metres(tap) - depth)));
            sum += tap.r * weight;
            weights += weight;
        }
    }
    o_color = vec4(vec3(sum / weights), 1.0);
}
)";

// Bright pass. Keeps only what should bloom, weighted by a soft knee so
// pixels do not pop in and out as they cross the threshold.
// Mirrors eng::bloom_weight / eng::luminance in postfx_math.cpp.
constexpr std::string_view kBrightFragment = R"(
in vec2 v_uv;
uniform sampler2D u_scene;
uniform float u_threshold;
uniform float u_knee;
out vec4 o_color;
void main() {
    vec3 color = texture(u_scene, v_uv).rgb;
    float l = dot(color, vec3(0.2126, 0.7152, 0.0722));
    float weight;
    if (u_knee <= 0.0) {
        weight = l > u_threshold ? 1.0 : 0.0;
    } else {
        float t = clamp((l - (u_threshold - u_knee)) / (2.0 * u_knee), 0.0, 1.0);
        weight = t * t * (3.0 - 2.0 * t);
    }
    o_color = vec4(color * weight, 1.0);
}
)";

// Separable Gaussian, run once horizontally and once vertically. Weights are
// a 9-tap kernel collapsed to 5 samples using linear filtering between
// texels, which is why the offsets are fractional.
constexpr std::string_view kBlurFragment = R"(
in vec2 v_uv;
uniform sampler2D u_source;
uniform vec2 u_direction;   // (1/width, 0) or (0, 1/height)
uniform bool u_direct;
out vec4 o_color;
void main() {
    const float offsets[3] = float[3](0.0, 1.3846153846, 3.2307692308);
    const float weights[3] = float[3](0.2270270270, 0.3162162162, 0.0702702703);
    // The two blur targets always match. Only the centre tap is integral.
    vec3 center = u_direct ? texelFetch(u_source, ivec2(gl_FragCoord.xy), 0).rgb
                           : texture(u_source, v_uv).rgb;
    vec3 sum = center * weights[0];
    for (int i = 1; i < 3; ++i) {
        vec2 delta = u_direction * offsets[i];
        sum += texture(u_source, v_uv + delta).rgb * weights[i];
        sum += texture(u_source, v_uv - delta).rgb * weights[i];
    }
    o_color = vec4(sum, 1.0);
}
)";

// WebGL presents sRGB bytes without the desktop framebuffer conversion.
// Encode only the final output. FXAA still samples linear tonemapped data.
// Mirrors eng::srgb_channel in postfx_math.cpp.
constexpr std::string_view kDisplayOutput = R"(
#ifdef GL_ES
uniform bool u_encode_srgb;
#endif
vec4 display_output(vec3 rgb) {
#ifdef GL_ES
    if (u_encode_srgb) {
        rgb = mix(1.055 * pow(rgb, vec3(1.0 / 2.4)) - 0.055, 12.92 * rgb,
                  lessThanEqual(rgb, vec3(0.0031308)));
    }
#endif
    return vec4(rgb, 1.0);
}
)";

// Composite bloom, apply exposure, ACES tonemap.
// Mirrors eng::aces_tonemap in postfx_math.cpp.
constexpr std::string_view kCompositeFragment = R"(
in vec2 v_uv;
uniform sampler2D u_scene;
uniform sampler2D u_bloom;
uniform float u_exposure;
uniform float u_bloom_intensity;
uniform bool u_direct;
out vec4 o_color;
vec3 aces(vec3 x) {
    const float a = 2.51, b = 0.03, c = 2.43, d = 0.59, e = 0.14;
    return clamp((x * (a * x + b)) / (x * (c * x + d) + e), 0.0, 1.0);
}
void main() {
    vec3 color = u_direct ? texelFetch(u_scene, ivec2(gl_FragCoord.xy), 0).rgb
                          : texture(u_scene, v_uv).rgb;
    color += texture(u_bloom, v_uv).rgb * u_bloom_intensity;
    o_color = display_output(aces(max(color * u_exposure, 0.0)));
}
)";

// FXAA 3.11 console-quality variant: cheap, and enough to take the hard edges
// off the arena's long straight lines. Runs on tonemapped LDR values, which
// is where luma-based edge detection belongs.
constexpr std::string_view kFxaaFragment = R"(
in vec2 v_uv;
uniform sampler2D u_source;
uniform vec2 u_texel;
uniform bool u_direct;
out vec4 o_color;
float luma(vec3 c) { return dot(c, vec3(0.299, 0.587, 0.114)); }
void main() {
    vec3 center;
    float l_nw, l_ne, l_sw, l_se;
    // Uniform across the draw. At 1:1 these five taps all land at texel
    // centres. texelFetch ignores CLAMP_TO_EDGE, even on a 1x1 canvas.
    if (u_direct) {
        ivec2 p = ivec2(gl_FragCoord.xy);
        ivec2 lo = max(p - 1, ivec2(0));
        ivec2 hi = min(p + 1, textureSize(u_source, 0) - 1);
        center = texelFetch(u_source, p, 0).rgb;
        l_nw = luma(texelFetch(u_source, lo, 0).rgb);
        l_ne = luma(texelFetch(u_source, ivec2(hi.x, lo.y), 0).rgb);
        l_sw = luma(texelFetch(u_source, ivec2(lo.x, hi.y), 0).rgb);
        l_se = luma(texelFetch(u_source, hi, 0).rgb);
    } else {
        center = texture(u_source, v_uv).rgb;
        l_nw = luma(texture(u_source, v_uv + vec2(-u_texel.x, -u_texel.y)).rgb);
        l_ne = luma(texture(u_source, v_uv + vec2( u_texel.x, -u_texel.y)).rgb);
        l_sw = luma(texture(u_source, v_uv + vec2(-u_texel.x,  u_texel.y)).rgb);
        l_se = luma(texture(u_source, v_uv + vec2( u_texel.x,  u_texel.y)).rgb);
    }
    float l_center = luma(center);

    float l_min = min(l_center, min(min(l_nw, l_ne), min(l_sw, l_se)));
    float l_max = max(l_center, max(max(l_nw, l_ne), max(l_sw, l_se)));
    // Flat enough to leave alone. Without this early out, FXAA smears
    // texture detail across the whole frame.
    if (l_max - l_min < 0.06 * l_max + 0.0312) {
        o_color = display_output(center);
        return;
    }

    vec2 direction = vec2(-((l_nw + l_ne) - (l_sw + l_se)),
                           ((l_nw + l_sw) - (l_ne + l_se)));
    float scale = 1.0 / (min(abs(direction.x), abs(direction.y)) + 1e-5);
    direction = clamp(direction * scale, vec2(-8.0), vec2(8.0)) * u_texel;

    vec3 a = 0.5 * (texture(u_source, v_uv + direction * (1.0 / 3.0 - 0.5)).rgb +
                    texture(u_source, v_uv + direction * (2.0 / 3.0 - 0.5)).rgb);
    vec3 b = a * 0.5 + 0.25 * (texture(u_source, v_uv + direction * -0.5).rgb +
                               texture(u_source, v_uv + direction * 0.5).rgb);
    float l_b = luma(b);
    o_color = display_output((l_b < l_min || l_b > l_max) ? a : b);
}
)";

}  // namespace

std::optional<PostFx> PostFx::create(int width, int height, float render_scale, bool baseline) {
    PostFx fx;
    fx.baseline_ = baseline;

    fx.ao_ = Shader::create("postfx_ao", kFullscreenVertex, kAoFragment);
    fx.ao_blur_ = Shader::create("postfx_ao_blur", kFullscreenVertex, kAoBlurFragment);
    fx.bright_ = Shader::create("postfx_bright", kFullscreenVertex, kBrightFragment);
    fx.blur_ = Shader::create("postfx_blur", kFullscreenVertex, kBlurFragment);
    fx.composite_ = Shader::create("postfx_composite", kFullscreenVertex,
                                   std::string(kDisplayOutput) + std::string(kCompositeFragment));
    fx.fxaa_ = Shader::create("postfx_fxaa", kFullscreenVertex,
                              std::string(kDisplayOutput) + std::string(kFxaaFragment));
    if (!fx.ao_ || !fx.ao_blur_ || !fx.bright_ || !fx.blur_ || !fx.composite_ || !fx.fxaa_) {
        return std::nullopt;
    }

    glGenVertexArrays(1, &fx.empty_vao_);

    if (!fx.resize(width, height, render_scale)) {
        return std::nullopt;
    }

    // Report the size actually allocated, which resize() may have clamped.
    log::info("Post-processing: {}x{}, scene target {}", fx.width(), fx.height(),
              fx.hdr() ? "RGBA16F" : "RGBA8 (no HDR)");
    return fx;
}

bool PostFx::resize(int width, int height, float render_scale) {
    // A degenerate size is clamped rather than rejected. The browser canvas
    // reports 0x0 until it has been laid out, so failing here would abort
    // startup on the web while working fine natively; the frame loop resizes
    // again once the real size arrives.
    drawable_ = {std::max(1, width), std::max(1, height)};
    const auto scaled = [render_scale](int pixels) {
        return std::max(1, static_cast<int>(std::round(static_cast<float>(pixels) * render_scale)));
    };
    width = scaled(drawable_.x);
    height = scaled(drawable_.y);
    if (width == width_ && height == height_) {
        return true;
    }

    const int half_width = half_resolution(width);
    const int half_height = half_resolution(height);

    auto scene = RenderTarget::create(width, height, /*hdr=*/true, /*with_depth=*/true);
    auto bloom_a = RenderTarget::create(half_width, half_height, true, false);
    auto bloom_b = RenderTarget::create(half_width, half_height, true, false);
    auto ldr = RenderTarget::create(width, height, /*hdr=*/false, false);
    if (!scene || !bloom_a || !bloom_b || !ldr) {
        return false;
    }

    scene_ = std::move(scene);
    bloom_a_ = std::move(bloom_a);
    bloom_b_ = std::move(bloom_b);
    ldr_ = std::move(ldr);
    width_ = width;
    height_ = height;
    return true;
}

PostFx::~PostFx() {
    if (empty_vao_ != 0) {
        glDeleteVertexArrays(1, &empty_vao_);
    }
}

PostFx::PostFx(PostFx&& other) noexcept
    : scene_(std::move(other.scene_)),
      bloom_a_(std::move(other.bloom_a_)),
      bloom_b_(std::move(other.bloom_b_)),
      ldr_(std::move(other.ldr_)),
      ao_(std::move(other.ao_)),
      ao_blur_(std::move(other.ao_blur_)),
      bright_(std::move(other.bright_)),
      blur_(std::move(other.blur_)),
      composite_(std::move(other.composite_)),
      fxaa_(std::move(other.fxaa_)),
      empty_vao_(std::exchange(other.empty_vao_, 0u)),
      drawable_(other.drawable_),
      width_(other.width_),
      height_(other.height_),
      last_pass_count_(other.last_pass_count_),
      baseline_(other.baseline_) {}

PostFx& PostFx::operator=(PostFx&& other) noexcept {
    if (this != &other) {
        if (empty_vao_ != 0) {
            glDeleteVertexArrays(1, &empty_vao_);
        }
        scene_ = std::move(other.scene_);
        bloom_a_ = std::move(other.bloom_a_);
        bloom_b_ = std::move(other.bloom_b_);
        ldr_ = std::move(other.ldr_);
        ao_ = std::move(other.ao_);
        ao_blur_ = std::move(other.ao_blur_);
        bright_ = std::move(other.bright_);
        blur_ = std::move(other.blur_);
        composite_ = std::move(other.composite_);
        fxaa_ = std::move(other.fxaa_);
        empty_vao_ = std::exchange(other.empty_vao_, 0u);
        drawable_ = other.drawable_;
        width_ = other.width_;
        height_ = other.height_;
        last_pass_count_ = other.last_pass_count_;
        baseline_ = other.baseline_;
    }
    return *this;
}

bool PostFx::hdr() const {
    return scene_ && scene_->hdr();
}

void PostFx::begin_scene(const glm::vec4& clear_color) {
    last_pass_count_ = 0;
    scene_->bind();
    // resolve() leaves these off for its fullscreen passes; the 3D scene
    // needs them back. Forgetting this renders the world with no depth test
    // at all, which looks like random geometry sorting.
    glEnable(GL_DEPTH_TEST);
    glClearColor(clear_color.r, clear_color.g, clear_color.b, clear_color.a);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
}

void PostFx::draw_fullscreen() const {
    glBindVertexArray(empty_vao_);
    glDrawArrays(GL_TRIANGLES, 0, 3);
    glBindVertexArray(0);
}

void PostFx::compute_ao(const glm::mat4& projection, bool high_quality) {
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_BLEND);

    // Both half-resolution targets are idle until resolve(). Switch FBOs
    // before sampling the depth attachment, then replace the depth binding
    // before switching back to the scene.
    bloom_a_->bind();
    ao_->bind();
    ao_->set_int("u_depth", 0);
    ao_->set_vec4("u_projection",
                  {projection[0][0], projection[1][1], projection[2][2], projection[3][2]});
    ao_->set_int("u_taps", high_quality ? 12 : 6);
    scene_->bind_depth(0);
    draw_fullscreen();
    ++last_pass_count_;

    bloom_b_->bind();
    ao_blur_->bind();
    ao_blur_->set_int("u_source", 0);
    bloom_a_->bind_color(0);
    draw_fullscreen();
    ++last_pass_count_;

    scene_->bind();
    glEnable(GL_DEPTH_TEST);
    // Reuse the opaque depth for early rejection in the expensive lit
    // pass. Blurring AO touched only the two half-resolution targets.
    if (baseline_)
        glClear(GL_DEPTH_BUFFER_BIT);
}

void PostFx::bind_ao(std::uint32_t unit) const {
    bloom_b_->bind_color(unit);
}

void PostFx::resolve(const Settings& settings) {
    // Fullscreen passes never need depth or blending; leaving either on is a
    // classic way to lose the whole post chain to a depth test.
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_BLEND);

    const bool bloom = settings.bloom && settings.bloom_intensity > 0.0f;

    if (bloom) {
        bloom_a_->bind();
        bright_->bind();
        bright_->set_int("u_scene", 0);
        bright_->set_float("u_threshold", settings.bloom_threshold);
        bright_->set_float("u_knee", settings.bloom_knee);
        scene_->bind_color(0);
        draw_fullscreen();
        ++last_pass_count_;

        const auto width = static_cast<float>(bloom_a_->width());
        const auto height = static_cast<float>(bloom_a_->height());

        blur_->bind();
        blur_->set_int("u_source", 0);
        blur_->set_int("u_direct", !baseline_);

        bloom_b_->bind();
        blur_->set_vec2("u_direction", {1.0f / width, 0.0f});
        bloom_a_->bind_color(0);
        draw_fullscreen();
        ++last_pass_count_;

        bloom_a_->bind();
        blur_->set_vec2("u_direction", {0.0f, 1.0f / height});
        bloom_b_->bind_color(0);
        draw_fullscreen();
        ++last_pass_count_;
    }

    // Composite + tonemap. With bloom off, u_bloom is still bound to
    // something valid (an unsampled texture unit is undefined behaviour on
    // some drivers) but scaled to zero.
    const bool fxaa = settings.fxaa;
    if (fxaa) {
        ldr_->bind();
    } else {
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glViewport(0, 0, drawable_.x, drawable_.y);
    }
    composite_->bind();
    const auto direct = direct_samples({width_, height_}, drawable_, fxaa);
    composite_->set_int("u_direct", !baseline_ && direct.composite);
    if constexpr (kGlIsWebGL)
        composite_->set_int("u_encode_srgb", !baseline_ && !fxaa);
    composite_->set_int("u_scene", 0);
    composite_->set_int("u_bloom", 1);
    composite_->set_float("u_exposure", settings.exposure);
    composite_->set_float("u_bloom_intensity", bloom ? settings.bloom_intensity : 0.0f);
    scene_->bind_color(0);
    bloom_a_->bind_color(1);
    draw_fullscreen();
    ++last_pass_count_;

    if (fxaa) {
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glViewport(0, 0, drawable_.x, drawable_.y);
        fxaa_->bind();
        if constexpr (kGlIsWebGL)
            fxaa_->set_int("u_encode_srgb", !baseline_);
        fxaa_->set_int("u_source", 0);
        fxaa_->set_int("u_direct", !baseline_ && direct.fxaa);
        fxaa_->set_vec2("u_texel",
                        {1.0f / static_cast<float>(width_), 1.0f / static_cast<float>(height_)});
        ldr_->bind_color(0);
        draw_fullscreen();
        ++last_pass_count_;
    }

    // The HUD and ImGui draw after this and expect a normal 2D state.
    glActiveTexture(GL_TEXTURE0);
}

}  // namespace eng
