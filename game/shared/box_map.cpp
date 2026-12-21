#include "game/shared/box_map.h"

#include <yyjson.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdlib>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "game/shared/objectives.h"

namespace game {
namespace {
bool label(yyjson_val* object, const char* field, std::string& value) {
    auto* v = yyjson_obj_get(object, field);
    if (!yyjson_is_str(v) || yyjson_get_len(v) > kBoxNameBytes)
        return false;
    value.assign(yyjson_get_str(v), yyjson_get_len(v));
    return std::none_of(value.begin(), value.end(),
                        [](unsigned char c) { return c < 32 || c == 127; });
}

bool number(yyjson_val* v, float& value) {
    const auto d = yyjson_get_num(v);
    if (!yyjson_is_num(v) || !std::isfinite(d) || std::abs(d) > 65536.0)
        return false;
    value = static_cast<float>(d);
    return true;
}

bool vector3(yyjson_val* object, const char* field, glm::vec3& value) {
    auto* a = yyjson_obj_get(object, field);
    return yyjson_arr_size(a) == 3 && number(yyjson_arr_get_first(a), value.x) &&
           number(yyjson_arr_get(a, 1), value.y) && number(yyjson_arr_get_last(a), value.z);
}

void vector3(yyjson_mut_doc* doc, yyjson_mut_val* object, const char* key, glm::vec3 value) {
    auto* a = yyjson_mut_obj_add_arr(doc, object, key);
    for (float v : {value.x, value.y, value.z})
        yyjson_mut_arr_add_float(doc, a, v);
}
}  // namespace

bool valid_box_material(std::string_view name) {
    return std::find(kBoxMaterials.begin(), kBoxMaterials.end(), name) != kBoxMaterials.end();
}

std::optional<BoxMap> read_box_map(std::string_view json, std::string& error) {
    error.clear();
    const auto fail = [&](std::string problem) -> std::optional<BoxMap> {
        error = std::move(problem);
        return std::nullopt;
    };
    if (json.size() > kBoxMapBytes)
        return fail("Map exceeds 64 KiB");
    std::unique_ptr<yyjson_doc, decltype(&yyjson_doc_free)> doc(
        yyjson_read(json.data(), json.size(), 0), yyjson_doc_free);
    auto* root = yyjson_doc_get_root(doc.get());
    BoxMap result;
    // Require every key exactly once. The field count also rules out
    // duplicate keys, unsupported extensions and implicit defaults.
    if (yyjson_obj_size(root) != 5 || !label(root, "name", result.name) ||
        !label(root, "author", result.author))
        return fail("Invalid map header or JSON");
    auto* modes = yyjson_obj_get(root, "modes");
    auto* boxes = yyjson_obj_get(root, "boxes");
    auto* markers = yyjson_obj_get(root, "markers");
    if (!yyjson_is_arr(modes) || yyjson_arr_size(modes) > 16)
        return fail("Invalid mode list");
    if (!yyjson_is_arr(boxes) || yyjson_arr_size(boxes) > kMaxBoxes)
        return fail("Expected a list of up to 400 boxes");
    if (!yyjson_is_arr(markers) || yyjson_arr_size(markers) > kMaxBoxMarkers)
        return fail("Expected a list of up to 128 markers");
    auto items = yyjson_arr_iter_with(modes);
    while (auto* item = yyjson_arr_iter_next(&items)) {
        if (!yyjson_is_str(item))
            return fail("Invalid mode");
        const std::string_view name(yyjson_get_str(item), yyjson_get_len(item));
        const auto mode = match_mode_from_name(name);
        if (!mode || match_mode_name(*mode) != name ||
            std::find(result.modes.begin(), result.modes.end(), *mode) != result.modes.end())
            return fail("Unknown or repeated mode");
        result.modes.push_back(*mode);
    }
    // The M126 editor advertised Zombies on every starter map. Keep the
    // other modes playable when reading those saves and library entries.
    // A Zombies-only draft stays editable and fails marker validation.
    if (result.modes.size() > 1)
        std::erase(result.modes, MatchMode::Zombies);
    items = yyjson_arr_iter_with(boxes);
    while (auto* item = yyjson_arr_iter_next(&items)) {
        auto& box = result.boxes.emplace_back();
        if (yyjson_obj_size(item) != 5 || !label(item, "name", box.name) ||
            !label(item, "material", box.material) || !valid_box_material(box.material) ||
            !vector3(item, "center", box.center) || !vector3(item, "size", box.size) ||
            !vector3(item, "rotation", box.rotation) ||
            glm::any(glm::lessThanEqual(box.size, glm::vec3{0})))
            return fail("Invalid box " + std::to_string(result.boxes.size()));
    }
    items = yyjson_arr_iter_with(markers);
    while (auto* item = yyjson_arr_iter_next(&items)) {
        auto& marker = result.markers.emplace_back();
        if (!label(item, "name", marker.name) || !vector3(item, "position", marker.position) ||
            !number(yyjson_obj_get(item, "yaw"), marker.yaw))
            return fail("Invalid marker " + std::to_string(result.markers.size()));
        const bool piece = breakable_marker(marker.name);
        if (yyjson_obj_size(item) != (piece ? 4u : 3u) ||
            (piece && !vector3(item, "size", marker.size)))
            return fail("Invalid marker dimensions on " + marker.name);
    }
    return result;
}

std::string write_box_map(const BoxMap& map) {
    std::unique_ptr<yyjson_mut_doc, decltype(&yyjson_mut_doc_free)> doc(yyjson_mut_doc_new(nullptr),
                                                                        yyjson_mut_doc_free);
    auto* d = doc.get();
    auto* root = yyjson_mut_obj(d);
    yyjson_mut_doc_set_root(d, root);
    const auto put = [d](yyjson_mut_val* obj, const char* key, const std::string& s) {
        yyjson_mut_obj_add_strn(d, obj, key, s.data(), s.size());
    };
    put(root, "name", map.name);
    put(root, "author", map.author);
    auto* modes = yyjson_mut_obj_add_arr(d, root, "modes");
    for (auto mode : map.modes) {
        const auto name = match_mode_name(mode);
        yyjson_mut_arr_add_strn(d, modes, name.data(), name.size());
    }
    auto* boxes = yyjson_mut_obj_add_arr(d, root, "boxes");
    for (const auto& box : map.boxes) {
        auto* item = yyjson_mut_arr_add_obj(d, boxes);
        put(item, "name", box.name);
        put(item, "material", box.material);
        vector3(d, item, "center", box.center);
        vector3(d, item, "size", box.size);
        vector3(d, item, "rotation", box.rotation);
    }
    auto* markers = yyjson_mut_obj_add_arr(d, root, "markers");
    for (const auto& marker : map.markers) {
        auto* item = yyjson_mut_arr_add_obj(d, markers);
        put(item, "name", marker.name);
        vector3(d, item, "position", marker.position);
        yyjson_mut_obj_add_float(d, item, "yaw", marker.yaw);
        if (breakable_marker(marker.name))
            vector3(d, item, "size", marker.size);
    }
    std::size_t size = 0;
    std::unique_ptr<char, decltype(&std::free)> out(yyjson_mut_write(d, 0, &size), std::free);
    return out ? std::string(out.get(), size) : std::string{};
}

BoxMap starter_box_map() {
    using enum MatchMode;
    return {"Courtyard",
            "Builder",
            {Tdm, Ffa, Ctf, Domination, Search, GunGame, KillConfirmed, Hardpoint, Survival,
             Infected, Oitc, Duel},
            {{"floor", "mat_floor", {0, -0.5f, 0}, {32, 1, 32}},
             {"north", "mat_wall", {0, 2, -16.5f}, {34, 4, 1}},
             {"south", "mat_wall", {0, 2, 16.5f}, {34, 4, 1}},
             {"east", "mat_wall", {16.5f, 2, 0}, {1, 4, 32}},
             {"west", "mat_wall", {-16.5f, 2, 0}, {1, 4, 32}},
             {"cover_e", "mat_pillar", {5, 1.5f, 3}, {2, 3, 7}},
             {"cover_w", "mat_pillar", {-5, 1.5f, -3}, {2, 3, 7}},
             {"crate_n", "mat_platform", {0, 0.6f, -8}, {5, 1.2f, 2}},
             {"crate_s", "mat_platform", {0, 0.6f, 8}, {5, 1.2f, 2}}},
            {{"spawn_0", {-12, 0.1f, 11}},
             {"spawn_1", {12, 0.1f, -11}},
             {"spawn_2", {-12, 0.1f, -11}},
             {"spawn_3", {12, 0.1f, 11}},
             {"spawn_4", {-12, 0.1f, 6}},
             {"spawn_5", {12, 0.1f, -6}},
             {"spawn_6", {-12, 0.1f, -6}},
             {"spawn_7", {12, 0.1f, 6}},
             {"flag_a", {-13, 0, 0}},
             {"flag_b", {13, 0, 0}},
             {"point_0", {-9, 0, 6}},
             {"point_1", {0, 0, 0}},
             {"point_2", {9, 0, -6}},
             {"hill_0", {0, 0, 0}},
             {"hill_1", {-10, 0, 10}},
             {"hill_2", {10, 0, -10}},
             {"site_a", {9, 0, 9}},
             {"site_b", {9, 0, -9}}}};
}
}  // namespace game
