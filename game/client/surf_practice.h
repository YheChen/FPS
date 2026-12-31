#pragma once

#include <array>
#include <span>
#include <string_view>

namespace game {

struct HudBindings;
struct MapMarkers;
struct PlayerState;
class SurfRecords;
struct SurfRun;

struct SurfCourse {
    const char* path;
    const char* id;
    const char* name;
    const char* tier;
    const char* description;
    std::span<const std::string_view> landing_tips{};
};

inline constexpr std::array<std::string_view, 2> kSkylineTips{
    "Next bank   /   Sprint off the orange stripe and strafe left",
    "Transfer   /   Ride right on blue, then switch left onto orange",
};

// The lobby, launch links and local match filter share this list. The first
// entry is the default for --surf and existing ?surf=1 links.
inline constexpr std::array kSurfCourses{
    SurfCourse{"maps/surf_lab.glb", "lab", "SURF LAB", "PRACTICE", "Learn to ride either bank"},
    SurfCourse{"maps/surf_skyline.glb", "skyline", "SKYLINE", "BEGINNER",
               "Ride both sides and transfer in midair", kSkylineTips},
};
inline constexpr float kSurfStartPitch = -0.32f;

constexpr const SurfCourse* surf_course(std::string_view path) {
    for (const auto& course : kSurfCourses)
        if (course.path == path)
            return &course;
    return nullptr;
}

constexpr bool is_surf_map(std::string_view path) {
    return surf_course(path) != nullptr;
}

void draw_surf_practice(const HudBindings& hints, std::string_view map_path,
                        const PlayerState& player, const MapMarkers& markers, const SurfRun& run,
                        const SurfRecords& records);

}  // namespace game
