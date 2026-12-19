#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

#include <glm/glm.hpp>

#include "game/client/fly_camera.h"
#include "game/client/map_history.h"

namespace game {

enum class EditorAction { None, Back, Play, Publish };

class MapEditor {
public:
    MapEditor();
    const BoxMap& map() const { return history_.draft.map; }
    void replace(BoxMap map);
    std::size_t revision() const { return history_.revision; }
    MatchMode play_mode() const { return mode_; }
    const eng::Camera& update(const eng::InputState& input, float dt, float aspect);
    EditorAction draw();
    const BoxMap& publication() const { return *publication_; }

private:
    enum class Tool { Select, Box, Marker };
    MapHistory history_;
    FlyCamera fly_;
    Tool tool_ = Tool::Select;
    MatchMode mode_ = MatchMode::Tdm;
    std::size_t marker_type_ = 0;
    int slot_ = 1;
    float grid_ = 1.0f;
    float elevation_ = 0;
    bool show_grid_ = true;
    std::optional<glm::vec3> drag_offset_;
    unsigned field_ = 0;
    glm::vec3 field_value_{};
    std::string status_;
    std::optional<BoxMap> publication_;
    std::vector<std::string> problems_;

    void viewport();
    void vector_field(const char* label, glm::vec3& value, float step, float low, float high);
    void inspector();
    void properties();
    bool files();
    void check_mode();
    void home();
};
}  // namespace game
