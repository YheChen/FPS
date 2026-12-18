#include "game/client/map_editor.h"

#include <imgui.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <format>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "game/client/mode_display.h"
#include "game/client/profile_ui.h"
#include "game/client/ui.h"
#include "game/shared/map_markers.h"
#include "game/shared/map_share.h"

#if defined(__EMSCRIPTEN__)
#include <emscripten/emscripten.h>

// clang-format off
EM_JS(int, fps_store_map, (int slot, const char* json), {
    try {
        localStorage.setItem("fps.map." + slot, UTF8ToString(json));
        return 1;
    } catch (error) { return 0; }
});
EM_JS(int, fps_read_map, (int slot, char* out, int capacity), {
    try {
        const data = slot ? localStorage.getItem("fps.map." + slot) : window.prompt("Paste map code");
        if (data && data.length < capacity && lengthBytesUTF8(data) < capacity &&
            !data.includes(String.fromCharCode(0))) {
            stringToUTF8(data, out, capacity);
            return 1;
        }
    } catch (error) {}
    return 0;
});
// clang-format on
#else
#include <filesystem>
#include <fstream>
#include <system_error>
#endif

namespace game {
namespace {
constexpr std::array<std::string_view, 19> marker_names{"spawn_{}",
                                                        "flag_a",
                                                        "flag_b",
                                                        "point_0",
                                                        "point_1",
                                                        "point_2",
                                                        "site_a",
                                                        "site_b",
                                                        "hill_{}",
                                                        "pickup_small_health_{}",
                                                        "pickup_large_health_{}",
                                                        "pickup_armor_{}",
                                                        "pickup_ammo_{}",
                                                        "jumppad_{}",
                                                        "jumppad_{}_target",
                                                        "teleport_{}_in",
                                                        "teleport_{}_out",
                                                        "glass_{}",
                                                        "crate_{}"};

bool store_map(int slot, const std::string& json) {
#if defined(__EMSCRIPTEN__)
    return fps_store_map(slot, json.c_str()) != 0;
#else
    const auto file = std::format("fps_map_{}.json", slot);
    const auto temp = file + ".tmp";
    std::ofstream out(temp, std::ios::binary | std::ios::trunc);
    out << json;
    out.close();
    if (!out)
        return false;
    std::error_code ec;
    std::filesystem::rename(temp, file, ec);
    return !ec;
#endif
}

// Slot zero pastes a share code. Bound the file read even for hand-written drafts.
std::optional<std::string> load_map(int slot) {
#if defined(__EMSCRIPTEN__)
    std::vector<char> data((slot ? kBoxMapBytes : kMaxMapCodeBytes) + 1);
    if (!fps_read_map(slot, data.data(), static_cast<int>(data.size())))
        return {};
    if (!slot)
        return decode_map_code(data.data());
    return std::string(data.data());
#else
    if (!slot) {
        const auto* code = ImGui::GetClipboardText();
        if (code)
            return decode_map_code(code);
        return {};
    }
    std::ifstream in(std::format("fps_map_{}.json", slot), std::ios::binary);
    std::string data(kBoxMapBytes + 1, '\0');
    in.read(data.data(), static_cast<std::streamsize>(data.size()));
    if (!in.eof() || in.bad())
        return {};
    data.resize(static_cast<std::size_t>(in.gcount()));
    return data;
#endif
}

void text_field(const char* label, std::string& value, MapHistory& history) {
    std::array<char, kBoxNameBytes + 1> text{};
    value.copy(text.data(), kBoxNameBytes);
    if (ImGui::InputText(label, text.data(), text.size())) {
        history.edit(ImGui::GetItemID());
        value = text.data();
    }
}

float snapped(float value, float step) {
    return std::round(value / step) * step;
}

}  // namespace

MapEditor::MapEditor() {
    home();
    check_mode();
}

void MapEditor::home() {
    // Leave the left third of the screen for the inspector.
    fly_.camera.position = {-10, 25, 25};
    fly_.camera.pitch = -glm::radians(45.0f);
    fly_.camera.yaw = 0;
    fly_.move_speed = 14;
    fly_.look_sensitivity = 0.005f;
}

void MapEditor::check_mode() {
    const auto& modes = map().modes;
    if (!modes.empty() && std::find(modes.begin(), modes.end(), mode_) == modes.end())
        mode_ = modes.front();
}

void MapEditor::replace(BoxMap next) {
    history_.edit();
    history_.draft = {std::move(next)};
    drag_offset_.reset();
    tool_ = Tool::Select;
    check_mode();
    home();
}

const eng::Camera& MapEditor::update(const eng::InputState& input, float dt, float aspect) {
    const auto& io = ImGui::GetIO();
    if (!io.WantTextInput && !io.KeyCtrl && !io.KeySuper && !ImGui::IsAnyItemActive())
        fly_.update(input, dt, !io.WantCaptureMouse && input.is_down(eng::MouseButton::Right));
    fly_.camera.aspect = aspect;
    return fly_.camera;
}

void MapEditor::viewport() {
    const auto& io = ImGui::GetIO();
    const auto& camera = fly_.camera;
    const auto vp = camera.view_projection();
    const auto size = io.DisplaySize;
    if (size.x <= 0 || size.y <= 0)
        return;
    const auto mouse = ImGui::IsMousePosValid() ? io.MousePos : ImVec2{-1, -1};
    auto& draft = history_.draft;
    auto& scene = draft.map;
    auto* canvas = ImGui::GetBackgroundDrawList();
    const auto screen = [&](glm::vec4 p) {
        return ImVec2{size.x * (0.5f + 0.5f * p.x / p.w), size.y * (0.5f - 0.5f * p.y / p.w)};
    };
    const auto line = [&](glm::vec3 a, glm::vec3 b, ImU32 color, float width) {
        auto p = vp * glm::vec4(a, 1);
        auto q = vp * glm::vec4(b, 1);
        if (p.w > q.w)
            std::swap(p, q);
        if (q.w <= camera.near_plane)
            return;
        if (p.w < camera.near_plane)
            p = glm::mix(p, q, (camera.near_plane - p.w) / (q.w - p.w));
        canvas->AddLine(screen(p), screen(q), color, width);
    };
    const auto outline = [&](const MapBox& box, ImU32 color) {
        const auto transform = box_transform(box);
        const auto corner = [&](unsigned i) {
            const glm::vec4 local{i & 1u ? 0.5f : -0.5f, i & 2u ? 0.5f : -0.5f,
                                  i & 4u ? 0.5f : -0.5f, 1};
            return glm::vec3{transform * local};
        };
        for (unsigned i = 0; i < 8; ++i)
            for (unsigned bit : {1u, 2u, 4u})
                if (!(i & bit))
                    line(corner(i), corner(i | bit), color, 2);
    };
    if (show_grid_) {
        const glm::vec3 base{snapped(camera.position.x + camera.forward().x * 24, grid_),
                             elevation_,
                             snapped(camera.position.z + camera.forward().z * 24, grid_)};
        const auto radius = grid_ * 24;
        for (int i = -24; i <= 24; ++i) {
            const float d = static_cast<float>(i) * grid_;
            const auto color = i % 4 ? IM_COL32(200, 220, 240, 38) : IM_COL32(235, 242, 250, 85);
            line(base + glm::vec3(d, 0, -radius), base + glm::vec3(d, 0, radius), color, 1);
            line(base + glm::vec3(-radius, 0, d), base + glm::vec3(radius, 0, d), color, 1);
        }
    }
    const bool over = !io.WantCaptureMouse && ImGui::IsMousePosValid() &&
                      mouse.x > ImGui::GetWindowWidth() && mouse.y < size.y - 41 * ui::scale();
    const bool click = over && ImGui::IsMouseClicked(ImGuiMouseButton_Left);
    const glm::vec4 near_world =
        glm::inverse(vp) * glm::vec4(2 * mouse.x / size.x - 1, 1 - 2 * mouse.y / size.y, -1, 1);
    const auto ray = over ? glm::normalize(glm::vec3{near_world} / near_world.w - camera.position)
                          : camera.forward();
    const auto plane = [&](float height) -> std::optional<glm::vec3> {
        if (!over || std::abs(ray.y) < 0.0001f)
            return {};
        const float t = (height - camera.position.y) / ray.y;
        if (t < camera.near_plane || t > camera.far_plane)
            return {};
        auto point = camera.position + ray * t;
        point.y = height;
        return point;
    };
    const auto snap = [&](glm::vec3 pos) {
        return glm::vec3{snapped(pos.x, grid_), pos.y, snapped(pos.z, grid_)};
    };

    std::optional<std::size_t> hover;
    float best = 16 * ui::scale();
    for (std::size_t i = 0; i < scene.markers.size(); ++i) {
        const auto& marker = scene.markers[i];
        const auto clip = vp * glm::vec4(marker.position, 1);
        if (clip.w < camera.near_plane)
            continue;
        const auto p = screen(clip);
        const float distance = std::hypot(mouse.x - p.x, mouse.y - p.y);
        if (over && distance < best) {
            best = distance;
            hover = i;
        }
        const bool active = draft.point() == &marker;
        const auto color = active ? ui::accent
                           : marker.name.starts_with("spawn_") || marker.name.starts_with("glass_")
                               ? IM_COL32(87, 220, 255, 255)
                               : IM_COL32(255, 153, 113, 255);
        if (breakable_marker(marker.name))
            outline({{}, {}, marker.position, marker.size}, color);
        canvas->AddCircleFilled(p, 7, ui::ink);
        canvas->AddCircleFilled(p, 5, color);
        if (active || (over && distance < 16)) {
            const auto extent = ui::measure(17, marker.name);
            canvas->AddRectFilled({p.x - extent.x / 2 - 5, p.y - 32},
                                  {p.x + extent.x / 2 + 5, p.y - 10}, ui::panel);
            ui::text(canvas, {p.x, p.y - 21}, 17, color, marker.name, {0.5f, 0.5f});
        }
    }
    if (tool_ != Tool::Select) {
        const auto hit = plane(elevation_);
        if (!hit)
            return;
        const auto p = snap(*hit);
        if (tool_ == Tool::Box) {
            MapBox box{"box_" + std::to_string(scene.boxes.size()), "mat_pillar",
                       p + glm::vec3{0, 1, 0}, glm::vec3{2}};
            outline(box, ui::accent);
            if (click && scene.boxes.size() < kMaxBoxes) {
                history_.edit();
                draft.marker = false;
                draft.index = scene.boxes.size();
                scene.boxes.push_back(std::move(box));
                tool_ = Tool::Select;
            }
        } else {
            const auto pattern = marker_names[marker_type_];
            auto center = p;
            glm::vec3 size_hint{1};
            if (breakable_marker(pattern)) {
                size_hint = pattern.starts_with("glass_") ? glm::vec3{3, 3, 0.1f} : glm::vec3{2};
                center.y += size_hint.y * 0.5f;
                outline({{}, {}, center, size_hint}, ui::accent);
            }
            const auto clip = vp * glm::vec4(center, 1);
            if (clip.w > camera.near_plane)
                canvas->AddCircle(screen(clip), 10, ui::accent, 0, 3);
            if (click && scene.markers.size() < kMaxBoxMarkers) {
                if (auto name = next_marker(scene, pattern)) {
                    history_.edit();
                    draft.marker = true;
                    draft.index = scene.markers.size();
                    scene.markers.push_back({*name, center, 0, size_hint});
                    tool_ = Tool::Select;
                } else {
                    status_ = breakable_marker(pattern)
                                  ? "All 64 glass and crate slots are in use."
                                  : "That marker already exists. Select it to move it.";
                }
            }
        }
        return;
    }

    if (click) {
        draft.marker = hover.has_value();
        draft.index = hover.value_or(scene.boxes.size());
        if (!hover) {
            float nearest = camera.far_plane;
            for (std::size_t i = 0; i < scene.boxes.size(); ++i) {
                const float distance = box_hit(scene.boxes[i], camera.position, ray, nearest);
                if (distance < nearest) {
                    draft.index = i;
                    nearest = distance;
                }
            }
        }
    }
    if (!ImGui::IsMouseDown(ImGuiMouseButton_Left))
        drag_offset_.reset();
    auto* pos = draft.box()     ? &draft.box()->center
                : draft.point() ? &draft.point()->position
                                : nullptr;
    if (!pos)
        return;
    if (const auto hit = plane(pos->y)) {
        if (click)
            drag_offset_ = *pos - *hit;
        if (drag_offset_ && ImGui::IsMouseDragging(ImGuiMouseButton_Left)) {
            auto next = snap(*hit + *drag_offset_);
            next.y = pos->y;
            if (*pos != next) {
                history_.edit(1);
                *pos = next;
            }
        }
    }
    if (draft.box())
        outline(*draft.box(), ui::accent);
}

void MapEditor::vector_field(const char* label, glm::vec3& value, float step, float low,
                             float high) {
    // Keep the unsnapped slider position while active so even sub-grid
    // motions accumulate. Only commit grid values to the map and history.
    const auto id = ImGui::GetID(label);
    auto next = field_ == id ? field_value_ : value;
    const auto prior = next;
    const bool changed = ImGui::DragFloat3(label, &next.x, step * 0.1f, low, high, "%.2f",
                                           ImGuiSliderFlags_AlwaysClamp);
    if (ImGui::IsItemActive()) {
        field_ = id;
        field_value_ = next;
    } else if (field_ == id) {
        field_ = 0;
    }
    if (!changed)
        return;
    for (int i = 0; i < 3; ++i) {
        if (next[i] != prior[i] && std::isfinite(next[i]))
            next[i] = std::clamp(snapped(next[i], step), low, high);
        else
            next[i] = value[i];
    }
    if (next != value) {
        history_.edit(id);
        value = next;
    }
}

void MapEditor::inspector() {
    auto& draft = history_.draft;
    auto& scene = draft.map;
    const float width =
        (ImGui::GetContentRegionAvail().x - 2 * ImGui::GetStyle().ItemSpacing.x) / 3;
    const auto tool = [&](const char* label, Tool value, bool allowed = true) {
        ImGui::BeginDisabled(!allowed);
        const bool selected = tool_ == value;
        if (selected)
            ImGui::PushStyleColor(ImGuiCol_Text, ui::accent);
        if (ImGui::Button(label, {width, 0}))
            tool_ = value;
        if (selected)
            ImGui::PopStyleColor();
        ImGui::EndDisabled();
    };
    tool("SELECT", Tool::Select);
    ImGui::SameLine();
    tool("+ BOX", Tool::Box, scene.boxes.size() < kMaxBoxes);
    ImGui::SameLine();
    tool("+ MARKER", Tool::Marker, scene.markers.size() < kMaxBoxMarkers);
    if (tool_ == Tool::Marker) {
        const auto label = [&](std::size_t i) {
            return next_marker(scene, marker_names[i])
                .value_or(std::string(marker_names[i]) + " (placed)");
        };
        if (ImGui::BeginCombo("Type", label(marker_type_).c_str())) {
            for (std::size_t i = 0; i < marker_names.size(); ++i)
                if (ImGui::Selectable(label(i).c_str(), i == marker_type_))
                    marker_type_ = i;
            ImGui::EndCombo();
        }
    }
    if (ImGui::BeginCombo("Snap", std::format("{:g} m", grid_).c_str())) {
        for (float step : {0.1f, 0.25f, 0.5f, 1.0f, 2.0f})
            if (ImGui::Selectable(std::format("{:g} m", step).c_str(), step == grid_))
                grid_ = step;
        ImGui::EndCombo();
    }
    ImGui::SetNextItemWidth(width * 1.5f);
    ImGui::InputFloat("Base Y", &elevation_, grid_, grid_ * 4, "%.2f");
    elevation_ = std::isfinite(elevation_) ? std::clamp(elevation_, -100.0f, 100.0f) : 0;
    ImGui::SameLine();
    ImGui::Checkbox("Grid", &show_grid_);
    if (tool_ != Tool::Select) {
        ImGui::TextWrapped("Click the grid to place. Choose SELECT to cancel.");
        return;
    }
    ImGui::Separator();
    ImGui::TextDisabled("%zu / %zu boxes   %zu / %zu markers", scene.boxes.size(), kMaxBoxes,
                        scene.markers.size(), kMaxBoxMarkers);
    const char* selected = draft.box()     ? draft.box()->name.c_str()
                           : draft.point() ? draft.point()->name.c_str()
                                           : "Pick an object";
    if (ImGui::BeginCombo("Object", selected)) {
        const auto objects = [&](const auto& items, bool marker) {
            for (std::size_t i = 0; i < items.size(); ++i) {
                const auto title =
                    std::format("{} {}    {}", marker ? "M" : "B", i + 1, items[i].name);
                if (ImGui::Selectable(title.c_str(), draft.marker == marker && draft.index == i)) {
                    draft.marker = marker;
                    draft.index = i;
                }
            }
        };
        objects(scene.boxes, false);
        objects(scene.markers, true);
        ImGui::EndCombo();
    }
    if (!draft.box() && !draft.point())
        return;
    if (auto* box = draft.box()) {
        text_field("Name", box->name, history_);
        if (ImGui::BeginCombo("Material", box->material.c_str())) {
            for (auto material : kBoxMaterials) {
                if (ImGui::Selectable(material.data(), material == box->material)) {
                    history_.edit();
                    box->material = material;
                }
            }
            ImGui::EndCombo();
        }
        vector_field("Center", box->center, grid_, -128, 128);
        vector_field("Size", box->size, grid_, grid_, 200);
        vector_field("Degrees", box->rotation, 1, -360, 360);
    } else if (auto* point = draft.point()) {
        text_field("Name", point->name, history_);
        if (breakable_marker(point->name)) {
            vector_field("Center", point->position, grid_, -128, 128);
            vector_field("Size", point->size, 0.05f, 0.05f, 200);
            if (ImGui::Button("Swap X and Z")) {
                history_.edit();
                std::swap(point->size.x, point->size.z);
            }
            if (point->yaw != 0 && ImGui::Button("Reset facing to zero")) {
                history_.edit();
                point->yaw = 0;
            }
        } else {
            vector_field("Position", point->position, grid_, -128, 128);
            auto yaw = point->yaw;
            if (ImGui::DragFloat("Facing", &yaw, 1, -360, 360, "%.1f",
                                 ImGuiSliderFlags_AlwaysClamp) &&
                std::isfinite(yaw)) {
                history_.edit(ImGui::GetItemID());
                point->yaw = yaw;
            }
        }
    }
    ImGui::TextDisabled("X   /   Y   /   Z      Ctrl + click to type");
    if (ImGui::Button("DELETE", {width, 0})) {
        history_.edit();
        const auto index = static_cast<std::ptrdiff_t>(draft.index);
        if (draft.marker)
            scene.markers.erase(scene.markers.begin() + index);
        else
            scene.boxes.erase(scene.boxes.begin() + index);
    }
}

void MapEditor::properties() {
    auto& scene = history_.draft.map;
    text_field("Map", scene.name, history_);
    text_field("Author", scene.author, history_);
    ImGui::SeparatorText("Supported modes");
    for (std::size_t i = 0; i < kModes.size(); ++i) {
        const auto mode = static_cast<MatchMode>(i);
        auto& modes = scene.modes;
        const auto it = std::find(modes.begin(), modes.end(), mode);
        bool supported = it != modes.end();
        if (ImGui::Checkbox(kModes[i].menu.data(), &supported)) {
            history_.edit();
            if (supported)
                modes.push_back(mode);
            else
                modes.erase(it);
            check_mode();
        }
    }
}

bool MapEditor::files() {
    ImGui::SliderInt("Slot", &slot_, 1, 8, "%d", ImGuiSliderFlags_AlwaysClamp);
#if defined(__EMSCRIPTEN__)
    ImGui::TextDisabled("Browser storage   /   fps.map.%d", slot_);
#else
    ImGui::TextDisabled("Working folder   /   fps_map_%d.json", slot_);
#endif
    const auto save = [&](bool share) {
        const auto json = write_box_map(map());
        std::string error;
        if (!read_box_map(json, error)) {
            status_ = error;
        } else if (share) {
            if (const auto code = encode_map_code(json)) {
                copy_text(*code, "Copy map code");
                status_ = std::format("Copied map code ({} characters).", code->size());
            } else {
                status_ = "Map exceeds 64 KB.";
            }
        } else {
            status_ = store_map(slot_, json) ? std::format("Saved to slot {}.", slot_)
                                             : "Could not save the map.";
        }
    };
    const auto load = [&](int slot) {
        const auto data = load_map(slot);
        if (!data) {
            status_ = slot ? "Slot empty or unavailable." : "Invalid or incomplete map code.";
            return;
        }
        auto next = read_box_map(*data, status_);
        if (next) {
            replace(std::move(*next));
            status_ = slot ? std::format("Loaded slot {}.", slot) : "Imported map code.";
        }
    };
    if (ImGui::Button("SAVE"))
        save(false);
    ImGui::SameLine();
    if (ImGui::Button("LOAD"))
        load(slot_);
    ImGui::SameLine();
    if (ImGui::Button("NEW MAP")) {
        replace(starter_box_map());
        status_ = "New draft.";
    }
    ImGui::TextWrapped(
        "Save replaces this slot. Undo restores the previous draft after Load, New or Paste.");
    ImGui::SeparatorText("Map library");
    if (ImGui::Button("PUBLISH SLOT")) {
        const auto data = load_map(slot_);
        if (!data) {
            status_ = "Save a map to this slot first.";
        } else if (auto saved = read_box_map(*data, status_)) {
            problems_ = validate_box_map(*saved);
            if (problems_.empty()) {
                publication_ = std::move(saved);
                ImGui::OpenPopup("Publish saved map?");
            } else {
                status_ = "Fix the saved slot before publishing.";
            }
        }
    }
    ImGui::TextWrapped("Publish the saved slot to the lobby server. Unsaved edits stay here.");
    bool publish = false;
    if (ImGui::BeginPopupModal("Publish saved map?", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::Text("Slot %d   /   %s", slot_, publication_->name.c_str());
        ImGui::Text("By %s", publication_->author.c_str());
        ImGui::TextUnformatted("Everyone on this server can play it.");
        if (ImGui::Button("PUBLISH")) {
            publish = true;
            ImGui::CloseCurrentPopup();
        }
        ImGui::SameLine();
        if (ImGui::Button("CANCEL"))
            ImGui::CloseCurrentPopup();
        ImGui::EndPopup();
    }
    ImGui::SeparatorText("Share code");
    if (ImGui::Button("COPY CODE"))
        save(true);
    ImGui::SameLine();
    if (ImGui::Button("PASTE CODE"))
        load(0);
    return publish;
}

EditorAction MapEditor::draw() {
    auto action = EditorAction::None;
    const auto& io = ImGui::GetIO();
    const float scale = ui::scale();
    const auto before = revision();
    const bool shortcut = !io.WantTextInput && (io.KeyCtrl || io.KeySuper);
    const bool z = shortcut && ImGui::IsKeyPressed(ImGuiKey_Z, false);
    if (!ImGui::IsAnyItemActive() && !ImGui::IsMouseDown(ImGuiMouseButton_Left)) {
        history_.release();
        field_ = 0;
    }
    ImGui::SetNextWindowPos({0, 0});
    ImGui::SetNextWindowSize({std::min(390 * scale, io.DisplaySize.x), io.DisplaySize.y});
    ImGui::Begin("##map_editor", nullptr,
                 ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoTitleBar |
                     ImGuiWindowFlags_NoSavedSettings);
    ImGui::SetWindowFontScale(scale);
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, {7 * scale, 5 * scale});
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, {7 * scale, 7 * scale});
    const float full = ImGui::GetContentRegionAvail().x;
    const float third = (full - 14 * scale) / 3;
    ImGui::PushItemWidth(full - 86 * scale);
    ImGui::TextColored(ImGui::ColorConvertU32ToFloat4(ui::accent), "MAP EDITOR");
    ImGui::SameLine(full - third + ImGui::GetStyle().WindowPadding.x);
    if (ImGui::Button("BACK", {third, 0}))
        action = EditorAction::Back;
    ImGui::BeginDisabled(!history_.can_undo());
    if (ImGui::Button("UNDO", {third, 0}) || (z && !io.KeyShift))
        history_.undo();
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::BeginDisabled(!history_.can_redo());
    if (ImGui::Button("REDO", {third, 0}) || (z && io.KeyShift) ||
        (shortcut && ImGui::IsKeyPressed(ImGuiKey_Y, false)))
        history_.redo();
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button("RESET VIEW", {third, 0}))
        home();
    check_mode();
    if (ImGui::BeginCombo("Test",
                          map().modes.empty() ? "Choose modes" : mode_display(mode_).menu.data())) {
        for (auto mode : map().modes)
            if (ImGui::Selectable(mode_display(mode).menu.data(), mode == mode_))
                mode_ = mode;
        ImGui::EndCombo();
    }
    const float half = (full - 7 * scale) / 2;
    const bool validate = ImGui::Button("VALIDATE", {half, 33 * scale});
    ImGui::SameLine();
    ImGui::PushStyleColor(ImGuiCol_Button, ui::accent);
    ImGui::PushStyleColor(ImGuiCol_Text, ui::ink);
    const bool play = ImGui::Button("PLAY", {half, 33 * scale});
    ImGui::PopStyleColor(2);
    if (validate || play) {
        problems_ = validate_box_map(map());
        status_ = problems_.empty() ? "Ready to play."
                                    : std::format("{} problems found", problems_.size());
        if (play && problems_.empty())
            action = EditorAction::Play;
    }
    if (!status_.empty())
        ImGui::TextWrapped("%s", status_.c_str());
    if (!problems_.empty()) {
        ImGui::BeginChild("##issues", {0, 100 * scale}, ImGuiChildFlags_Borders);
        ImGui::PushStyleColor(ImGuiCol_Text, ui::danger);
        for (const auto& problem : problems_)
            ImGui::TextWrapped("%s", problem.c_str());
        ImGui::PopStyleColor();
        ImGui::EndChild();
    }
    bool file_action = false;
    if (ImGui::BeginTabBar("##pages")) {
        if (ImGui::BeginTabItem("BUILD")) {
            inspector();
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("MAP & MODES")) {
            properties();
            ImGui::EndTabItem();
        }
        if (ImGui::BeginTabItem("FILES & SHARE")) {
            const auto prior = revision();
            if (files())
                action = EditorAction::Publish;
            file_action = revision() != prior;
            ImGui::EndTabItem();
        }
        ImGui::EndTabBar();
    }
    viewport();
    if (before != revision()) {
        problems_.clear();
        if (!file_action)
            status_.clear();
    }
    ImGui::PopItemWidth();
    ImGui::PopStyleVar(2);
    ImGui::End();

    const auto size = io.DisplaySize;
    auto* canvas = ImGui::GetBackgroundDrawList();
    canvas->AddRectFilled({390 * scale, size.y - 41 * scale}, size, ui::panel);
    ui::text(canvas, {401 * scale, size.y - 21 * scale}, 16 * scale, ui::white,
             "Left drag   Move      /      Right drag   Look      /      WASD   Fly      /      "
             "Space   Up      /      Shift   Down",
             {0, 0.5f});
    return action;
}

}  // namespace game
