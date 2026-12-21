#include "engine/assets/gltf_loader.h"

#define CGLTF_IMPLEMENTATION
#include <cgltf.h>

#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG
#define STBI_MAX_DIMENSIONS 4096
#define STBI_NO_STDIO_WRITE
#include <stb_image.h>

#include <yyjson.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <memory>
#include <numbers>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "engine/core/log.h"

namespace eng {

namespace {

std::string path_string(const std::filesystem::path& path) {
    return path.string();
}

// Bound work before allocating from file-supplied lengths. The largest shipped
// arena is about 1 MiB with under 90,000 JSON values and 11,000 vertices.
constexpr std::size_t kMaxAssetBytes = 16 * 1024 * 1024;
constexpr std::size_t kMaxJsonBytes = 4 * 1024 * 1024;
constexpr std::size_t kMaxImagePixels = 16 * 1024 * 1024;

std::optional<std::vector<std::uint8_t>> read_asset_bytes(const std::filesystem::path& path) {
    std::ifstream stream(path, std::ios::binary | std::ios::ate);
    const std::streamoff length = stream.tellg();
    if (length <= 0 || length > static_cast<std::streamoff>(kMaxAssetBytes))
        return std::nullopt;
    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(length));
    stream.seekg(0);
    if (!stream.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(length)))
        return std::nullopt;
    return bytes;
}

bool valid_structure(yyjson_val* value, unsigned depth, bool in_extras = false) {
    if (depth > 64)
        return false;
    if (yyjson_is_obj(value)) {
        // Reject duplicate fields before cgltf fills the same object twice.
        if (yyjson_obj_size(value) > 256)
            return false;
        std::vector<std::string_view> keys;
        auto iter = yyjson_obj_iter_with(value);
        while (auto* key = yyjson_obj_iter_next(&iter)) {
            const std::string_view name{yyjson_get_str(key), yyjson_get_len(key)};
            auto* child = yyjson_obj_iter_get_val(key);
            // Application metadata can reuse layout names for unrelated values.
            if (!in_extras &&
                (name == "byteLength" || name == "byteOffset" || name == "byteStride" ||
                 name == "count") &&
                (!yyjson_is_uint(child) || yyjson_get_uint(child) > kMaxAssetBytes))
                return false;
            if (std::ranges::find(keys, name) != keys.end() ||
                !valid_structure(child, depth + 1, in_extras || name == "extras"))
                return false;
            keys.push_back(name);
        }
    } else if (yyjson_is_arr(value)) {
        if (yyjson_arr_size(value) > 16384)
            return false;
        auto iter = yyjson_arr_iter_with(value);
        while (auto* item = yyjson_arr_iter_next(&iter))
            if (!valid_structure(item, depth + 1, in_extras))
                return false;
    } else if (yyjson_is_num(value)) {
        const auto number = yyjson_get_num(value);
        if (!std::isfinite(number) || std::abs(number) > std::numeric_limits<float>::max() ||
            (yyjson_is_int(value) && std::abs(number) > std::numeric_limits<int>::max()))
            return false;
    }
    return true;
}

// Check the GLB envelope and strict JSON syntax before handing the document
// to cgltf's token reader. No allocation depends on a claimed chunk length.
bool valid_document(std::span<const std::uint8_t> bytes) {
    if (bytes.size() < 12 || bytes.size() > kMaxAssetBytes)
        return false;
    if (std::memcmp(bytes.data(), "glTF", 4) == 0) {
        const auto field = [&](std::size_t offset) {
            std::uint32_t result;
            std::memcpy(&result, bytes.data() + offset, sizeof(result));
            return result;
        };
        if (bytes.size() < 20 || field(4) != 2 || field(8) != bytes.size())
            return false;
        const auto length = field(12);
        if (length % 4 || length > bytes.size() - 20 ||
            std::memcmp(bytes.data() + 16, "JSON", 4) != 0)
            return false;
        const auto end = 20 + length;
        if (end != bytes.size() &&
            (bytes.size() - end < 8 || field(end) % 4 || field(end) != bytes.size() - end - 8 ||
             std::memcmp(bytes.data() + end + 4, "BIN\0", 4) != 0))
            return false;
        bytes = bytes.subspan(20, length);
    }
    if (bytes.empty() || bytes.size() > kMaxJsonBytes)
        return false;
    const std::unique_ptr<yyjson_doc, decltype(&yyjson_doc_free)> doc(
        yyjson_read(reinterpret_cast<const char*>(bytes.data()), bytes.size(), YYJSON_READ_NOFLAG),
        yyjson_doc_free);
    if (!doc || yyjson_doc_get_val_count(doc.get()) > 262144)
        return false;
    auto* root = yyjson_doc_get_root(doc.get());
    return yyjson_equals_str(yyjson_obj_get(yyjson_obj_get(root, "asset"), "version"), "2.0") &&
           valid_structure(root, 0);
}

bool consume(std::size_t& remaining, std::size_t amount) {
    if (amount > remaining)
        return false;
    remaining -= amount;
    return true;
}

bool valid_layout(const cgltf_data& data, bool from_memory) {
    std::size_t remaining = kMaxAssetBytes;
    for (std::size_t i = 0; i < data.buffers_count; ++i) {
        const auto& buffer = data.buffers[i];
        if (!buffer.size || !consume(remaining, buffer.size))
            return false;
        if (!buffer.uri) {
            if (i != 0 || !data.bin || buffer.size > data.bin_size)
                return false;
        } else if (std::string_view uri{buffer.uri}; uri.starts_with("data:")) {
            const auto comma = uri.find(',');
            if (comma == uri.npos || uri.size() - comma - 1 < (buffer.size * 8 + 5) / 6)
                return false;
        } else if (from_memory) {
            return false;
        }
    }
    for (std::size_t i = 0; i < data.images_count; ++i)
        if (from_memory && data.images[i].uri)
            return false;
    for (std::size_t i = 0; i < data.buffer_views_count; ++i) {
        const auto& view = data.buffer_views[i];
        if (!view.buffer || !view.size || view.offset > view.buffer->size ||
            view.size > view.buffer->size - view.offset || view.has_meshopt_compression)
            return false;
    }
    // cgltf_validate itself reads indices. Validate physical alignment and
    // ranges first, using subtraction/division so large counts cannot wrap.
    for (std::size_t i = 0; i < data.accessors_count; ++i) {
        const auto& a = data.accessors[i];
        const auto* view = a.buffer_view;
        const auto unit = cgltf_component_size(a.component_type);
        const auto element = cgltf_calc_size(a.type, a.component_type);
        if (!view || a.is_sparse || !unit || !element || !a.count || a.offset > view->size ||
            element > view->size - a.offset || (view->offset + a.offset) % unit ||
            a.stride < element || a.stride > 252 || a.stride % unit ||
            a.count - 1 > (view->size - a.offset - element) / a.stride)
            return false;
    }
    // A single small buffer can be referenced repeatedly. Bound the expanded
    // model, including index scans in cgltf_validate, not just the source file.
    std::size_t vertices = 262144, indices = 786432, samples = 524288;
    for (std::size_t i = 0; i < data.meshes_count; ++i) {
        const auto& mesh = data.meshes[i];
        for (std::size_t p = 0; p < mesh.primitives_count; ++p) {
            const auto& primitive = mesh.primitives[p];
            if (!primitive.attributes_count || !primitive.indices ||
                !consume(vertices, primitive.attributes[0].data->count) ||
                !consume(indices, primitive.indices->count) || primitive.indices->count % 3)
                return false;
        }
    }
    for (std::size_t i = 0; i < data.skins_count; ++i) {
        const auto& skin = data.skins[i];
        if (skin.inverse_bind_matrices && (skin.inverse_bind_matrices->type != cgltf_type_mat4 ||
                                           skin.inverse_bind_matrices->count != skin.joints_count))
            return false;
    }
    for (std::size_t i = 0; i < data.animations_count; ++i) {
        const auto& animation = data.animations[i];
        for (std::size_t j = 0; j < animation.channels_count; ++j)
            if (!consume(samples, animation.channels[j].sampler->input->count))
                return false;
    }
    // Keep parent walks bounded even before the validator checks cycles.
    for (std::size_t i = 0; i < data.nodes_count; ++i) {
        unsigned depth = 0;
        for (auto* node = data.nodes[i].parent; node; node = node->parent)
            if (++depth > 128)
                return false;
    }
    return true;
}

bool unpack(const cgltf_accessor* source, std::span<float> values) {
    return cgltf_accessor_unpack_floats(source, values.data(), values.size()) == values.size() &&
           std::ranges::all_of(values, [](float v) { return std::isfinite(v); });
}

// glTF permits arbitrary extras. Only a top-level member of an object
// overrides a default; a duplicate would make that override ambiguous.
template <typename T>
bool read_extra(const cgltf_extras& extras, const char* name, T& out,
                bool (*parse)(yyjson_val*, T&)) {
    if (extras.data == nullptr || extras.data[0] != '{')
        return true;

    const std::unique_ptr<yyjson_doc, decltype(&yyjson_doc_free)> doc(
        yyjson_read(extras.data, std::strlen(extras.data), YYJSON_READ_NOFLAG), yyjson_doc_free);
    if (!doc)
        return false;

    yyjson_val* tag = nullptr;
    auto iter = yyjson_obj_iter_with(yyjson_doc_get_root(doc.get()));
    while (auto* key = yyjson_obj_iter_next(&iter)) {
        if (yyjson_equals_str(key, name)) {
            if (tag != nullptr)
                return false;
            tag = yyjson_obj_iter_get_val(key);
        }
    }
    return tag == nullptr || parse(tag, out);
}

bool read_surface(yyjson_val* tag, Surface& out) {
    constexpr std::pair<const char*, Surface> names[]{
        {"default", Surface::Default}, {"metal", Surface::Metal}, {"concrete", Surface::Concrete},
        {"brick", Surface::Brick},     {"wood", Surface::Wood},   {"glass", Surface::Glass},
        {"dirt", Surface::Dirt}};
    for (const auto& [name, surface] : names) {
        if (yyjson_equals_str(tag, name)) {
            out = surface;
            return true;
        }
    }
    return false;
}

// Upper bound for a single input to the RGBA16F scene target.
constexpr float kMaxIntensity = 65504.0f;

bool usable_direction(glm::vec3 direction) {
    const float length_sq = glm::dot(direction, direction);
    return std::isfinite(length_sq) && length_sq >= 1e-12f;
}

bool read_lighting(yyjson_val* block, GltfLighting& out) {
    if (!yyjson_is_obj(block))
        return false;

    std::size_t fields = 0;
    const auto vector = [&](const char* name, glm::vec3& value, bool direction = false) {
        auto* array = yyjson_obj_get(block, name);
        if (array == nullptr)
            return true;
        ++fields;
        if (yyjson_arr_size(array) != 3)
            return false;
        for (glm::length_t i = 0; i < 3; ++i) {
            auto* component = yyjson_arr_get(array, static_cast<std::size_t>(i));
            if (!yyjson_is_num(component))
                return false;
            const double number = yyjson_get_num(component);
            if (!std::isfinite(number) || std::abs(number) > std::numeric_limits<float>::max() ||
                (!direction && (number < 0 || number > 1)))
                return false;
            value[i] = static_cast<float>(number);
        }
        return true;
    };
    const auto scalar = [&](const char* name, float& value) {
        auto* field = yyjson_obj_get(block, name);
        if (field == nullptr)
            return true;
        ++fields;
        if (!yyjson_is_num(field))
            return false;
        const double number = yyjson_get_num(field);
        if (!std::isfinite(number) || number < 0 || number > kMaxIntensity)
            return false;
        value = static_cast<float>(number);
        return true;
    };
    // Counting the recognized fields also rejects duplicate keys and typos.
    return vector("sun_direction", out.sun_direction, true) &&
           usable_direction(out.sun_direction) && vector("sun_color", out.sun_color) &&
           vector("ambient", out.ambient) && vector("horizon_color", out.horizon_color) &&
           vector("zenith_color", out.zenith_color) && vector("ground_color", out.ground_color) &&
           vector("sky_sun_color", out.sky_sun_color) &&
           scalar("sun_intensity", out.sun_intensity) && scalar("fog_density", out.fog_density) &&
           scalar("fog_start", out.fog_start) && scalar("fog_falloff", out.fog_falloff) &&
           fields == yyjson_obj_size(block);
}

std::optional<GltfLamp> read_lamp(const cgltf_light& light, const glm::mat4& world) {
    GltfLamp lamp;
    lamp.position = glm::vec3{world[3]};
    lamp.color = {light.color[0], light.color[1], light.color[2]};
    lamp.intensity = light.intensity;
    lamp.range = light.range;
    lamp.spot = light.type == cgltf_light_type_spot;
    if ((!lamp.spot && light.type != cgltf_light_type_point) ||
        !std::isfinite(glm::dot(lamp.position, lamp.position)) ||
        !glm::all(glm::greaterThanEqual(lamp.color, glm::vec3{0.0f})) ||
        !glm::all(glm::lessThanEqual(lamp.color, glm::vec3{1.0f})) ||
        !(lamp.intensity >= 0.0f && lamp.intensity <= kMaxIntensity) ||
        !(lamp.range >= 0.0f && lamp.range <= 65504.0f))
        return std::nullopt;

    if (lamp.spot) {
        // KHR_lights_punctual points down local -Z. The transform places
        // and aims the light; scale must not change its range or cone.
        const glm::vec3 direction = -glm::vec3{world[2]};
        const float inner = light.spot_inner_cone_angle;
        const float outer = light.spot_outer_cone_angle;
        if (!usable_direction(direction) ||
            !(inner >= 0.0f && inner < outer && outer <= std::numbers::pi_v<float> * 0.5f))
            return std::nullopt;
        lamp.direction = glm::normalize(direction);
        lamp.inner_cos = std::cos(inner);
        lamp.outer_cos = std::cos(outer);
        if (lamp.inner_cos <= lamp.outer_cos)
            return std::nullopt;  // no representable falloff interval
    }
    return lamp;
}

std::optional<MeshData> read_primitive(const cgltf_primitive& primitive,
                                       const std::filesystem::path& path) {
    if (primitive.type != cgltf_primitive_type_triangles) {
        log::warn("glTF '{}': skipping non-triangle primitive", path.string());
        return std::nullopt;
    }

    const cgltf_accessor* positions = nullptr;
    const cgltf_accessor* normals = nullptr;
    const cgltf_accessor* uvs = nullptr;
    const cgltf_accessor* joints = nullptr;
    const cgltf_accessor* weights = nullptr;
    for (cgltf_size i = 0; i < primitive.attributes_count; ++i) {
        const cgltf_attribute& attribute = primitive.attributes[i];
        if (attribute.type == cgltf_attribute_type_position) {
            positions = attribute.data;
        } else if (attribute.type == cgltf_attribute_type_normal) {
            normals = attribute.data;
        } else if (attribute.type == cgltf_attribute_type_texcoord && attribute.index == 0) {
            uvs = attribute.data;
        } else if (attribute.type == cgltf_attribute_type_joints && attribute.index == 0) {
            joints = attribute.data;
        } else if (attribute.type == cgltf_attribute_type_weights && attribute.index == 0) {
            weights = attribute.data;
        }
    }
    if (positions == nullptr) {
        log::error("glTF '{}': primitive has no POSITION attribute", path.string());
        return std::nullopt;
    }
    if (primitive.indices == nullptr) {
        log::error("glTF '{}': non-indexed primitives are not supported", path.string());
        return std::nullopt;
    }

    if (positions->type != cgltf_type_vec3 || (normals && normals->type != cgltf_type_vec3) ||
        (uvs && uvs->type != cgltf_type_vec2) || (joints && joints->type != cgltf_type_vec4) ||
        (weights && weights->type != cgltf_type_vec4))
        return std::nullopt;
    const cgltf_size vertex_count = positions->count;
    MeshData mesh;
    mesh.vertices.resize(vertex_count);

    std::vector<float> scratch(vertex_count * 3);
    if (!unpack(positions, scratch)) {
        log::error("glTF '{}': failed to unpack POSITION", path.string());
        return std::nullopt;
    }
    for (cgltf_size v = 0; v < vertex_count; ++v) {
        mesh.vertices[v].position = {scratch[v * 3 + 0], scratch[v * 3 + 1], scratch[v * 3 + 2]};
    }

    if (normals != nullptr && normals->count == vertex_count) {
        if (!unpack(normals, scratch))
            return std::nullopt;
        for (cgltf_size v = 0; v < vertex_count; ++v) {
            mesh.vertices[v].normal = {scratch[v * 3 + 0], scratch[v * 3 + 1], scratch[v * 3 + 2]};
        }
    }

    if (uvs != nullptr && uvs->count == vertex_count) {
        std::vector<float> uv_scratch(vertex_count * 2);
        if (!unpack(uvs, uv_scratch))
            return std::nullopt;
        for (cgltf_size v = 0; v < vertex_count; ++v) {
            mesh.vertices[v].uv = {uv_scratch[v * 2 + 0], uv_scratch[v * 2 + 1]};
        }
    }

    if (joints != nullptr && weights != nullptr && joints->count == vertex_count &&
        weights->count == vertex_count) {
        // Joint indices are integers (u8 or u16 in practice), so they go
        // through read_uint rather than the float unpacker.
        std::array<cgltf_uint, 4> joint_scratch{};
        std::vector<float> weight_scratch(vertex_count * 4);
        if (!unpack(weights, weight_scratch))
            return std::nullopt;
        for (cgltf_size v = 0; v < vertex_count; ++v) {
            if (cgltf_accessor_read_uint(joints, v, joint_scratch.data(), 4)) {
                mesh.vertices[v].joints = {joint_scratch[0], joint_scratch[1], joint_scratch[2],
                                           joint_scratch[3]};
            }
            mesh.vertices[v].weights = {weight_scratch[v * 4 + 0], weight_scratch[v * 4 + 1],
                                        weight_scratch[v * 4 + 2], weight_scratch[v * 4 + 3]};
        }
    }

    mesh.indices.resize(primitive.indices->count);
    for (cgltf_size i = 0; i < primitive.indices->count; ++i) {
        const cgltf_size index = cgltf_accessor_read_index(primitive.indices, i);
        if (index >= vertex_count) {
            log::error("glTF '{}': index {} out of range ({} vertices)", path.string(),
                       static_cast<std::uint64_t>(index), static_cast<std::uint64_t>(vertex_count));
            return std::nullopt;
        }
        mesh.indices[i] = static_cast<std::uint32_t>(index);
    }

    // After the indices, because the tangent of a vertex is an average over
    // every triangle that uses it.
    generate_tangents(mesh);
    return mesh;
}

// Decodes one glTF image to RGBA8. Images live either inside the file
// (a buffer view, which is what .glb uses) or beside it as a URI.
std::optional<GltfImage> decode_image(const cgltf_image& image,
                                      const std::filesystem::path& gltf_path,
                                      std::size_t& pixels_left) {
    GltfImage out;
    out.name = image.name != nullptr ? image.name : "";

    const stbi_uc* encoded = nullptr;
    int encoded_size = 0;
    std::vector<std::uint8_t> file_bytes;

    if (image.buffer_view != nullptr && image.buffer_view->buffer != nullptr &&
        image.buffer_view->buffer->data != nullptr) {
        encoded = static_cast<const stbi_uc*>(image.buffer_view->buffer->data) +
                  image.buffer_view->offset;
        encoded_size = static_cast<int>(image.buffer_view->size);
    } else if (image.uri != nullptr) {
        if (std::strncmp(image.uri, "data:", 5) == 0) {
            log::warn("glTF '{}': data: URI images are not supported", path_string(gltf_path));
            return out;
        }
        const std::filesystem::path file = gltf_path.parent_path() / image.uri;
        auto contents = read_asset_bytes(file);
        if (!contents) {
            log::warn("glTF '{}': missing texture file '{}'", path_string(gltf_path), image.uri);
            return out;
        }
        file_bytes = std::move(*contents);
        encoded = file_bytes.data();
        encoded_size = static_cast<int>(file_bytes.size());
    } else {
        return out;  // nothing to decode
    }

    int channels = 0;
    int width = 0, height = 0;
    if (!stbi_info_from_memory(encoded, encoded_size, &width, &height, &channels)) {
        // Keep the image slot so the renderer can use its missing-texture checkerboard.
        log::warn("glTF '{}': unreadable image '{}'", path_string(gltf_path), out.name);
        return out;
    }
    if (width <= 0 || height <= 0 || width > STBI_MAX_DIMENSIONS || height > STBI_MAX_DIMENSIONS ||
        !consume(pixels_left, static_cast<std::size_t>(width) * static_cast<std::size_t>(height)))
        return std::nullopt;
    stbi_uc* pixels =
        stbi_load_from_memory(encoded, encoded_size, &out.width, &out.height, &channels, 4);
    if (pixels == nullptr) {
        log::warn("glTF '{}': failed to decode image '{}' ({})", path_string(gltf_path), out.name,
                  stbi_failure_reason());
        out.width = 0;
        out.height = 0;
        return out;
    }
    const std::size_t byte_count =
        static_cast<std::size_t>(out.width) * static_cast<std::size_t>(out.height) * 4;
    out.pixels.assign(pixels, pixels + byte_count);
    stbi_image_free(pixels);
    return out;
}

}  // namespace

std::vector<GltfLamp> nearest_lamps(std::span<const GltfLamp> lamps, glm::vec3 camera) {
    // Rank by squared distance, then node order. Only the winning eight
    // indices need storage, regardless of the number of fixtures on a map.
    std::array<std::pair<float, std::size_t>, kMaxLamps> best{};
    auto end = best.begin();
    for (std::size_t i = 0; i < lamps.size(); ++i) {
        const auto offset = lamps[i].position - camera;
        const auto candidate = std::pair{glm::dot(offset, offset), i};
        const auto slot = std::lower_bound(best.begin(), end, candidate);
        if (slot == best.end())
            continue;
        if (end != best.end())
            ++end;
        std::move_backward(slot, end - 1, end);
        *slot = candidate;
    }
    std::vector<GltfLamp> result;
    result.reserve(std::min(lamps.size(), best.size()));
    for (auto it = best.begin(); it != end; ++it)
        result.push_back(lamps[it->second]);
    return result;
}

namespace {
std::optional<GltfModel> import_gltf(std::span<const std::uint8_t> bytes,
                                     const std::filesystem::path& path, bool decode_images) {
    if (!valid_document(bytes)) {
        log::error("glTF '{}': malformed or oversized document", path.string());
        return std::nullopt;
    }
    // A caller can pass a subspan at any address. cgltf reads typed indices
    // directly from a GLB's binary chunk, which needs four-byte alignment.
    std::vector<std::uint8_t> aligned;
    if (reinterpret_cast<std::uintptr_t>(bytes.data()) % alignof(std::uint32_t)) {
        aligned.assign(bytes.begin(), bytes.end());
        bytes = aligned;
    }
    cgltf_options options{};
    cgltf_data* data = nullptr;
    cgltf_result result = cgltf_parse(&options, bytes.data(), bytes.size(), &data);
    if (result != cgltf_result_success) {
        log::error("glTF '{}': parse failed (cgltf result {})", path.string(),
                   static_cast<int>(result));
        return std::nullopt;
    }
    // RAII for the cgltf allocation.
    struct DataGuard {
        cgltf_data* data;
        ~DataGuard() { cgltf_free(data); }
    } guard{data};

    if (!valid_layout(*data, path.empty())) {
        log::error("glTF '{}': unsupported or unsafe buffer layout", path.string());
        return std::nullopt;
    }
    // A null base path also disables cgltf's filesystem fallback.
    result = cgltf_load_buffers(&options, data, path.empty() ? nullptr : path.string().c_str());
    if (result != cgltf_result_success) {
        log::error("glTF '{}': buffer load failed (cgltf result {})", path.string(),
                   static_cast<int>(result));
        return std::nullopt;
    }
    if (cgltf_validate(data) != cgltf_result_success) {
        log::error("glTF '{}': validation failed", path.string());
        return std::nullopt;
    }

    GltfModel model;

    const cgltf_scene* scene = data->scene;
    if (scene == nullptr && data->scenes_count != 0)
        scene = &data->scenes[0];
    if (scene != nullptr && !read_extra(scene->extras, "lighting", model.lighting, read_lighting)) {
        log::error("glTF '{}': invalid or duplicate scene extras.lighting", path.string());
        return std::nullopt;
    }

    if (decode_images) {
        std::size_t pixels_left = kMaxImagePixels;
        model.images.reserve(data->images_count);
        for (cgltf_size i = 0; i < data->images_count; ++i) {
            auto image = decode_image(data->images[i], path, pixels_left);
            if (!image)
                return std::nullopt;
            model.images.push_back(std::move(*image));
        }
    } else {
        // Keep indices valid for code that inspects materials without pixels.
        model.images.resize(data->images_count);
    }

    model.materials.reserve(data->materials_count);
    for (cgltf_size i = 0; i < data->materials_count; ++i) {
        const cgltf_material& material = data->materials[i];
        GltfMaterial out;
        out.name = material.name != nullptr ? material.name : "";
        if (!read_extra(material.extras, "surface", out.surface, read_surface)) {
            log::error("glTF '{}': material {} ('{}') has invalid or duplicate extras.surface",
                       path.string(), i, out.name);
            return std::nullopt;
        }
        if (!read_extra(material.extras, "tread", out.tread, read_surface)) {
            log::error("glTF '{}': material {} ('{}') has invalid or duplicate extras.tread",
                       path.string(), i, out.name);
            return std::nullopt;
        }
        if (material.alpha_mode == cgltf_alpha_mode_mask)
            out.alpha_mode = AlphaMode::Mask;
        else if (material.alpha_mode == cgltf_alpha_mode_blend)
            out.alpha_mode = AlphaMode::Blend;
        out.alpha_cutoff = material.alpha_cutoff;
        if (!std::isfinite(out.alpha_cutoff) || out.alpha_cutoff < 0.0f) {
            log::error("glTF '{}': invalid alphaCutoff on material {}", path.string(), i);
            return std::nullopt;
        }
        if (material.has_pbr_metallic_roughness != 0) {
            const cgltf_pbr_metallic_roughness& pbr = material.pbr_metallic_roughness;
            const float* c = pbr.base_color_factor;
            out.base_color = {c[0], c[1], c[2], c[3]};
            out.metallic = pbr.metallic_factor;
            out.roughness = pbr.roughness_factor;
            if (pbr.base_color_texture.texture != nullptr &&
                pbr.base_color_texture.texture->image != nullptr) {
                out.base_color_image =
                    static_cast<int>(pbr.base_color_texture.texture->image - data->images);
            }
        }
        if (material.normal_texture.texture != nullptr &&
            material.normal_texture.texture->image != nullptr) {
            out.normal_image =
                static_cast<int>(material.normal_texture.texture->image - data->images);
            out.normal_scale = material.normal_texture.scale;
        }
        out.emissive = {material.emissive_factor[0], material.emissive_factor[1],
                        material.emissive_factor[2]};
        model.materials.push_back(std::move(out));
    }

    model.meshes.reserve(data->meshes_count);
    for (cgltf_size i = 0; i < data->meshes_count; ++i) {
        const cgltf_mesh& mesh = data->meshes[i];
        GltfMesh out;
        out.name = mesh.name != nullptr ? mesh.name : "";
        for (cgltf_size p = 0; p < mesh.primitives_count; ++p) {
            auto primitive_mesh = read_primitive(mesh.primitives[p], path);
            if (!primitive_mesh) {
                return std::nullopt;
            }
            GltfPrimitive primitive;
            primitive.mesh = std::move(*primitive_mesh);
            if (mesh.primitives[p].material != nullptr) {
                primitive.material =
                    static_cast<int>(mesh.primitives[p].material - data->materials);
            }
            out.primitives.push_back(std::move(primitive));
        }
        model.meshes.push_back(std::move(out));
    }

    // Keep the original node indices for meshes, joints and animation.
    // Only lamps descending from a root in the selected scene light it.
    std::vector<bool> scene_roots;
    if (scene != nullptr && data->lights_count != 0) {
        scene_roots.resize(data->nodes_count);
        for (cgltf_size i = 0; i < scene->nodes_count; ++i)
            scene_roots[cgltf_node_index(data, scene->nodes[i])] = true;
    }
    for (cgltf_size i = 0; i < data->nodes_count; ++i) {
        const cgltf_node& node = data->nodes[i];
        GltfNode out;
        out.name = node.name != nullptr ? node.name : "";
        if (node.extras.data)
            out.extras = node.extras.data;
        cgltf_node_transform_world(&node, &out.transform[0][0]);

        if (node.light != nullptr && node.light->type != cgltf_light_type_directional) {
            const cgltf_node* root = &node;
            while (root->parent != nullptr)
                root = root->parent;
            if (scene == nullptr || scene_roots[cgltf_node_index(data, root)]) {
                const auto lamp = read_lamp(*node.light, out.transform);
                if (!lamp) {
                    log::error("glTF '{}': invalid punctual light at node {}", path.string(), i);
                    return std::nullopt;
                }
                model.lamps.push_back(*lamp);
            }
        }

        // Local TRS as well as the flattened world matrix: animation has to
        // re-pose the hierarchy each frame, which a flattened matrix cannot
        // express. cgltf leaves these at their defaults when the file used a
        // matrix instead, and has_* says which form was authored.
        if (node.has_translation != 0) {
            out.translation = {node.translation[0], node.translation[1], node.translation[2]};
        }
        if (node.has_rotation != 0) {
            // glTF stores xyzw; glm::quat's constructor takes w first.
            out.rotation =
                glm::quat{node.rotation[3], node.rotation[0], node.rotation[1], node.rotation[2]};
        }
        if (node.has_scale != 0) {
            out.scale = {node.scale[0], node.scale[1], node.scale[2]};
        }

        if (node.mesh != nullptr) {
            out.mesh = static_cast<int>(node.mesh - data->meshes);
        }
        if (node.skin != nullptr) {
            out.skin = static_cast<int>(node.skin - data->skins);
        }
        if (node.parent != nullptr) {
            out.parent = static_cast<int>(node.parent - data->nodes);
        }
        out.children.reserve(node.children_count);
        for (cgltf_size c = 0; c < node.children_count; ++c) {
            out.children.push_back(static_cast<int>(node.children[c] - data->nodes));
        }
        model.nodes.push_back(std::move(out));
    }

    model.skins.reserve(data->skins_count);
    for (cgltf_size i = 0; i < data->skins_count; ++i) {
        const cgltf_skin& skin = data->skins[i];
        GltfSkin out;
        out.name = skin.name != nullptr ? skin.name : "";
        out.joints.reserve(skin.joints_count);
        for (cgltf_size j = 0; j < skin.joints_count; ++j) {
            out.joints.push_back(static_cast<int>(skin.joints[j] - data->nodes));
        }
        if (skin.skeleton != nullptr) {
            out.skeleton_root = static_cast<int>(skin.skeleton - data->nodes);
        }
        if (skin.inverse_bind_matrices != nullptr) {
            const cgltf_size count = skin.inverse_bind_matrices->count;
            std::vector<float> scratch(count * 16);
            if (unpack(skin.inverse_bind_matrices, scratch)) {
                out.inverse_bind_matrices.resize(count);
                for (cgltf_size m = 0; m < count; ++m) {
                    // glTF matrices are column-major, same as glm.
                    std::memcpy(&out.inverse_bind_matrices[m][0][0], &scratch[m * 16],
                                sizeof(float) * 16);
                }
            }
        }
        if (out.inverse_bind_matrices.size() != out.joints.size()) {
            // Without a matching inverse bind matrix per joint the skin
            // cannot be posed, and guessing identity would silently render a
            // mangled mesh.
            log::error("glTF '{}': skin '{}' has {} joints but {} inverse bind matrices",
                       path.string(), out.name, out.joints.size(),
                       out.inverse_bind_matrices.size());
            return std::nullopt;
        }
        model.skins.push_back(std::move(out));
    }

    model.animations.reserve(data->animations_count);
    for (cgltf_size i = 0; i < data->animations_count; ++i) {
        const cgltf_animation& animation = data->animations[i];
        GltfAnimation out;
        out.name = animation.name != nullptr ? animation.name : "";
        for (cgltf_size c = 0; c < animation.channels_count; ++c) {
            const cgltf_animation_channel& channel = animation.channels[c];
            if (channel.target_node == nullptr || channel.sampler == nullptr) {
                continue;
            }
            GltfAnimationChannel out_channel;
            out_channel.node = static_cast<int>(channel.target_node - data->nodes);
            switch (channel.target_path) {
                case cgltf_animation_path_type_translation:
                    out_channel.path = GltfAnimationPath::Translation;
                    break;
                case cgltf_animation_path_type_rotation:
                    out_channel.path = GltfAnimationPath::Rotation;
                    break;
                case cgltf_animation_path_type_scale:
                    out_channel.path = GltfAnimationPath::Scale;
                    break;
                default:
                    continue;  // weights (morph targets) are not supported
            }

            const cgltf_accessor* times = channel.sampler->input;
            const cgltf_accessor* values = channel.sampler->output;
            if (times == nullptr || values == nullptr || times->count == 0 ||
                values->count != times->count) {
                continue;
            }
            const cgltf_size components = out_channel.path == GltfAnimationPath::Rotation ? 4u : 3u;

            out_channel.times.resize(times->count);
            if (times->type != cgltf_type_scalar ||
                values->type != (components == 4 ? cgltf_type_vec4 : cgltf_type_vec3) ||
                !unpack(times, out_channel.times))
                return std::nullopt;
            std::vector<float> scratch(values->count * components);
            if (!unpack(values, scratch))
                return std::nullopt;
            out_channel.values.resize(values->count);
            for (cgltf_size k = 0; k < values->count; ++k) {
                out_channel.values[k] = {scratch[k * components + 0], scratch[k * components + 1],
                                         scratch[k * components + 2],
                                         components == 4 ? scratch[k * components + 3] : 0.0f};
            }
            out.duration_seconds = std::max(out.duration_seconds, out_channel.times.back());
            out.channels.push_back(std::move(out_channel));
        }
        model.animations.push_back(std::move(out));
    }

    std::size_t decoded = 0;
    for (const GltfImage& image : model.images) {
        if (image.valid()) {
            ++decoded;
        }
    }
    log::info(
        "glTF '{}': {} nodes, {} meshes, {} materials, {}/{} images decoded, {} skins, {} "
        "animations",
        path.string(), model.nodes.size(), model.meshes.size(), model.materials.size(), decoded,
        model.images.size(), model.skins.size(), model.animations.size());
    return model;
}

}  // namespace

std::optional<GltfModel> load_gltf(const std::filesystem::path& path, bool decode_images) {
    const auto bytes = read_asset_bytes(path);
    if (!bytes) {
        log::error("glTF '{}': unreadable or oversized file", path.string());
        return std::nullopt;
    }
    return import_gltf(*bytes, path, decode_images);
}

std::optional<GltfModel> load_gltf(std::span<const std::uint8_t> bytes, bool decode_images) {
    return import_gltf(bytes, {}, decode_images);
}

}  // namespace eng
