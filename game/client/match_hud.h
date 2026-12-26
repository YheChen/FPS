#pragma once

#include <cstdint>
#include <string_view>

#include <glm/glm.hpp>

#include "engine/physics/physics_world.h"
#include "engine/rendering/camera.h"
#include "game/client/net_client.h"
#include "game/shared/map_markers.h"
#include "game/shared/weapon.h"

namespace game {

struct HudBindings;

class Hotbar;
class PingMarkers;
struct GrenadeHud;
struct Settings;

// Two 238-unit corner plates, up to eight compact cards and 10-unit gutters.
// Armour, streaks and chat all leave room for the same extra row.
inline constexpr float kSlotGutters = 2 * (238.0f + 10.0f);
inline constexpr float kStackSlotsBelow = kSlotGutters + kMaxWeapons * 62.0f;
inline constexpr float kStreakTop = 120.0f;
inline constexpr float kStackedStreakTop = kStreakTop + 34.0f;
inline constexpr float kRewardHeight = 25.0f;
float inventory_scale(bool touch);

void draw_match_hud(const NetClient& net, const eng::Camera& camera, double render_tick,
                    const ObjectiveLayout& layout, const HudBindings& hints);
void draw_nameplates(const NetClient& net, const eng::Camera& camera,
                     const eng::PhysicsWorld& world, double render_tick, std::uint8_t watching);
void draw_ping_markers(const eng::Camera& camera, const PingMarkers& pings);

// The local loadout includes prediction. Use the same bar as input, including
// sparse inventories. Practice has no connection and keeps a local tally.
void draw_player_hud(const PlayerState& player, const Loadout& loadout, const Arsenal& arsenal,
                     const NetClient* net, int practice_kills, int practice_deaths, bool tutorial,
                     const Settings& settings, const Hotbar& hotbar, const GrenadeHud& grenades);

// World position of the label's anchor. Drawn underneath scoreboard and menus.
void draw_world_label(const eng::Camera& camera, const glm::vec3& anchor, std::string_view label,
                      const glm::vec3& color);

}  // namespace game
