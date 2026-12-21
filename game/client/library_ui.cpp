#include "game/client/library_ui.h"

#include <imgui.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <format>
#include <string>
#include <string_view>
#include <vector>

#include <glm/glm.hpp>

#include "game/client/library_state.h"
#include "game/client/menu_panel.h"
#include "game/client/mode_display.h"
#include "game/client/net_client.h"
#include "game/client/ui.h"
#include "game/shared/box_map.h"
#include "game/shared/objectives.h"
#include "game/shared/protocol.h"

namespace game {
namespace {

// Project all eight transformed corners. The convex hull includes the
// visible sides of pitched ramps, even when the top face is edge-on.
struct Footprint {
    std::array<ImVec2, 16> corners{};
    std::size_t count = 0;
    bool floor = false;
    float height = 0;
};

Footprint project(const MapBox& box) {
    const auto transform = box_transform(box);
    std::array<ImVec2, 8> points;
    for (unsigned i = 0; i < points.size(); ++i) {
        const auto world = transform * glm::vec4(i & 1u ? 0.5f : -0.5f, i & 2u ? 0.5f : -0.5f,
                                                 i & 4u ? 0.5f : -0.5f, 1.0f);
        points[i] = {world.x, world.z};
    }
    std::sort(points.begin(), points.end(),
              [](ImVec2 a, ImVec2 b) { return a.x == b.x ? a.y < b.y : a.x < b.x; });
    Footprint shape;
    shape.floor = box.material == "mat_floor";
    shape.height = box.center.y + box.size.y * 0.5f;
    const auto add = [&](ImVec2 c, std::size_t base) {
        while (shape.count >= base + 2) {
            const auto a = shape.corners[shape.count - 2];
            const auto b = shape.corners[shape.count - 1];
            if ((b.x - a.x) * (c.y - a.y) > (b.y - a.y) * (c.x - a.x))
                break;
            --shape.count;
        }
        shape.corners[shape.count++] = c;
    };
    for (auto point : points)
        add(point, 0);
    const auto base = shape.count - 1;
    for (std::size_t i = points.size() - 1; i > 0; --i)
        add(points[i - 1], base);
    --shape.count;
    return shape;
}

void draw_plan(const MenuPanel& p, const BoxMap& map, float width) {
    std::vector<Footprint> shapes;
    shapes.reserve(map.boxes.size());
    auto low = ImVec2{1e6f, 1e6f};
    auto high = ImVec2{-1e6f, -1e6f};
    for (const auto& box : map.boxes) {
        const auto& shape = shapes.emplace_back(project(box));
        for (std::size_t i = 0; i < shape.count; ++i) {
            const auto point = shape.corners[i];
            low.x = std::min(low.x, point.x);
            low.y = std::min(low.y, point.y);
            high.x = std::max(high.x, point.x);
            high.y = std::max(high.y, point.y);
        }
    }
    std::stable_sort(shapes.begin(), shapes.end(), [](const Footprint& a, const Footprint& b) {
        return a.floor != b.floor ? a.floor : a.height < b.height;
    });
    const float zoom = std::min((width - 20) / std::max(1.0f, high.x - low.x),
                                228.0f / std::max(1.0f, high.y - low.y));
    const auto screen = [&](ImVec2 point) {
        return p.at(width / 2 + (point.x - (low.x + high.x) / 2) * zoom,
                    305 + (point.y - (low.y + high.y) / 2) * zoom);
    };
    p.draw->AddRectFilled(p.at(0, 180), p.at(width, 430), ui::ink);
    p.draw->PushClipRect(p.at(0, 180), p.at(width, 430), true);
    for (auto& shape : shapes) {
        if (shape.count < 3)
            continue;
        for (std::size_t i = 0; i < shape.count; ++i)
            shape.corners[i] = screen(shape.corners[i]);
        const auto count = static_cast<int>(shape.count);
        p.draw->AddConvexPolyFilled(
            shape.corners.data(), count,
            shape.floor ? IM_COL32(46, 63, 78, 255) : IM_COL32(143, 171, 189, 255));
        p.draw->AddPolyline(shape.corners.data(), count, ui::ink, ImDrawFlags_Closed, p.scale);
    }
    for (const auto& marker : map.markers)
        if (marker.name.starts_with("spawn_"))
            p.draw->AddCircleFilled(screen({marker.position.x, marker.position.z}), 3 * p.scale,
                                    ui::accent);
    p.draw->PopClipRect();
    p.draw->AddRect(p.at(0, 180), p.at(width, 430), ui::line);
}

std::string stats(const LibraryEntry& item) {
    return std::format("{} plays   /   {} votes{}", item.plays, item.votes,
                       item.featured ? "   /   FEATURED" : "");
}

}  // namespace

void LibraryScreen::open(NetClient& net, const BoxMap* publish, bool new_room) {
    *this = {};
    if (publish) {
        publishing_ = net.publish_map(*publish);
        upload_failed_ = !publishing_;
    }
    if (!publishing_)
        net.request_library({LibraryAction::Newest});
    if (new_room && !net.room_settings().ready_up) {
        // Solo modes can auto-start while the host browses. Keep the newly
        // created private room in warmup until the host is ready.
        auto setup = net.room_settings();
        setup.ready_up = true;
        net.apply_room_settings(setup);
        room_ready_ = ImGui::GetTime() + 1.1;
    }
}

LibraryChoice LibraryScreen::draw(ImVec2 origin, float scale, NetClient& net) {
    const MenuPanel p{ImGui::GetWindowDrawList(), origin, scale,
                      std::min(810.0f, (ImGui::GetIO().DisplaySize.x - 2 * origin.x) / scale)};
    const auto& library = net.library();
    if (publishing_ && !library.busy()) {
        publishing_ = false;
        net.request_library({LibraryAction::Newest});
    }
    const auto* item = library.entry(selected_);
    p.label(0, 130, 43, p.width - 132, ui::white, item ? item->name : "MAP LIBRARY", true);
    if (p.button("back", p.width - 117, 130, 117, item ? "ALL MAPS" : "SESSION")) {
        if (!item)
            return LibraryChoice::Back;
        selected_.clear();
        return LibraryChoice::None;
    }
    LibraryChoice choice = LibraryChoice::None;
    if (item)
        choice = detail(p, net, *item);
    else
        browse(p, net);
    if (!library.feedback().empty() || upload_failed_) {
        p.label(0, 637, 18, p.width, ui::accent,
                upload_failed_ ? "Could not upload this slot. Check the map and the host's warmup."
                               : library.feedback());
    } else if (library.busy()) {
        p.label(0, 637, 18, p.width, ui::muted,
                publishing_ ? "Publishing saved map..." : "Waiting for server...");
    } else if (!item) {
        p.label(
            0, 637, 17, p.width, ui::muted,
            "Select a map to preview it. Publish saved slots in the editor under Files & Share.");
    }
    return choice;
}

void LibraryScreen::browse(const MenuPanel& p, NetClient& net) {
    const auto& library = net.library();
    const auto& page = library.page();
    const auto order = page ? page->order : LibraryAction::Newest;
    const auto index = page ? page->page : std::uint16_t{0};
    const bool enabled = !library.busy();
    const float half = (p.width - 8) / 2;
    if (p.button("newest", 0, 192, half, "NEWEST", order == LibraryAction::Newest, enabled))
        net.request_library({LibraryAction::Newest});
    if (p.button("popular", half + 8, 192, half, "MOST VOTES", order == LibraryAction::Popular,
                 enabled))
        net.request_library({LibraryAction::Popular});
    if (!page || page->items.empty()) {
        p.label(0, 281, 22, p.width, ui::muted,
                library.busy() ? "Loading..."
                : page         ? "No maps on this page."
                               : "Refresh to load the library.");
    } else {
        for (std::size_t i = 0; i < page->items.size(); ++i) {
            const auto& item = page->items[i];
            const float y = 264 + static_cast<float>(i) * 77;
            ImGui::PushID(static_cast<int>(i));
            if (p.button("map", 0, y, p.width, "", false, enabled, 70)) {
                selected_ = item.map;
                mode_ = 0;
                reason_ = ReportReason::Other;
                confirm_.reset();
                upload_failed_ = false;
                if (!library.preview(item.map))
                    net.request_library({LibraryAction::Download, item.map});
            }
            ImGui::PopID();
            const float split = p.width * 0.55f;
            p.label(14, y - 13, 23, split - 20, ui::white, item.name, true);
            p.label(14, y + 13, 16, split - 20, ui::muted, "by " + item.author);
            p.label(split, y - 13, 17, p.width - split - 12, item.featured ? ui::accent : ui::white,
                    stats(item), true);
            std::string modes;
            for (auto mode : item.modes) {
                if (!modes.empty())
                    modes += " / ";
                modes += match_mode_name(mode);
                if (modes.size() >= 20 && item.modes.size() > 3) {
                    modes = std::format("{} modes   /   {}", item.modes.size(),
                                        mode_display(item.modes.front()).menu);
                    break;
                }
            }
            p.label(split, y + 13, 16, p.width - split - 12, ui::muted, modes);
        }
    }

    if (p.button("prev", 0, 578, 100, "PREV", false, enabled && index > 0))
        net.request_library({order, {}, static_cast<std::uint16_t>(index - 1)});
    if (p.button("next", p.width - 100, 578, 100, "NEXT", false,
                 enabled && page && page->more && index < 31))
        net.request_library({order, {}, static_cast<std::uint16_t>(index + 1)});
    if (p.button("refresh", 108, 578, p.width - 216,
                 std::format("REFRESH   /   PAGE {}", index + 1), false, enabled))
        net.request_library({order, {}, index});
}

LibraryChoice LibraryScreen::detail(const MenuPanel& p, NetClient& net, const LibraryEntry& item) {
    const auto& library = net.library();
    const bool enabled = !library.busy();
    const bool admin = net.moderation().admin();
    const float w = p.width;
    const float plan = std::min(354.0f, w * 0.48f);
    const float x = plan + 18;
    const float right = w - x;
    const auto preview = library.preview(item.map);
    if (preview) {
        draw_plan(p, *preview, plan);
    } else if (p.button("retry", 0, 301, plan, enabled ? "RETRY PREVIEW" : "DOWNLOADING...", false,
                        enabled)) {
        net.request_library({LibraryAction::Download, item.map});
    }
    p.label(x, 197, 21, right, ui::white, "by " + item.author, true);
    p.label(x, 226, 18, right, item.featured ? ui::accent : ui::muted, stats(item));
    p.label(x, 276, 16, right, ui::muted,
            std::format("MODE   {} / {}", mode_ + 1, item.modes.size()), true);
    if (p.button("previous_mode", x, 314, 37, "<", false, item.modes.size() > 1))
        mode_ = (mode_ + item.modes.size() - 1) % item.modes.size();
    if (p.button("next_mode", w - 37, 314, 37, ">", false, item.modes.size() > 1))
        mode_ = (mode_ + 1) % item.modes.size();
    if (mode_ >= item.modes.size())
        return LibraryChoice::None;
    const auto mode = item.modes[mode_];
    p.label(x + right / 2, 314, 21, right - 84, ui::white, mode_display(mode).heading, true, true);

    const bool vote = library.can_vote(item.map) && !net.spectator();
    if (p.button("vote", x, 373, right, item.voted ? "UPVOTED" : "UPVOTE", vote, enabled && vote))
        net.request_library({LibraryAction::Vote, item.map});
    p.label(x, 415, 16, right, ui::muted,
            vote || item.voted ? "One vote per profile." : "Finish an online match here to vote.");
    const float half = (w - 8) / 2;
    if (!admin && confirm_ && *confirm_ != LibraryAction::Report)
        confirm_.reset();
    if (confirm_) {
        if (*confirm_ == LibraryAction::Report)
            reason_ = p.reasons(478, reason_);
        else
            p.label(0, 478, 20, w, ui::danger, "Remove this map from the server for everyone?",
                    true);
        if (p.button("cancel", 0, 536, half, "CANCEL"))
            confirm_.reset();
        else if (p.button("confirm", half + 8, 536, half,
                          *confirm_ == LibraryAction::Report ? "SEND REPORT" : "CONFIRM REMOVAL",
                          true, enabled)) {
            net.request_library(
                {*confirm_, item.map, 0,
                 *confirm_ == LibraryAction::Report ? reason_ : ReportReason::Other});
            confirm_.reset();
        }
        return LibraryChoice::None;
    }
    const auto humans = static_cast<std::size_t>(std::count_if(
        net.players().begin(), net.players().end(),
        [](const auto& player) { return !player.second.bot && !player.second.name.empty(); }));
    const bool host = net.room_owner() && net.match_phase() != MatchPhase::Playing &&
                      net.competition().stage != SeriesStage::Playing;
    const bool supported = mode != MatchMode::Zombies;
    const bool available = host && supported && (mode != MatchMode::Duel || humans <= 2) &&
                           (mode != MatchMode::Survival || humans < kMaxPlayers);
    if (p.button("bots", 0, 471, half, "LEAVE & PLAY OFFLINE", false,
                 enabled && preview && supported)) {
        setup_ = library_setup(item, mode, 1);
        return LibraryChoice::Bots;
    }
    if (p.button("host", half + 8, 471, half, "PLAY IN THIS ROOM", true,
                 available && enabled && preview && ImGui::GetTime() >= room_ready_)) {
        setup_ = library_setup(item, mode, humans);
        setup_.spectators = net.room_settings().spectators;
        return LibraryChoice::Private;
    }
    p.label(0, 514, 16, w, ui::muted,
            !supported  ? "Zombies requires a map with boarded windows."
            : available ? "Private match opens in warmup. Choose Ready on the Team tab."
            : host      ? "Too many players for this mode."
                        : "Only the host can start a private game during warmup or intermission.");
    const float stride = (w + 8) / (admin ? 3.0f : 1.0f);
    if (p.button("report", 0, 568, stride - 8, "REPORT MAP", false, enabled))
        confirm_ = LibraryAction::Report;
    if (admin) {
        if (p.button("feature", stride, 568, stride - 8, item.featured ? "UNFEATURE" : "FEATURE",
                     false, enabled))
            net.request_library(
                {item.featured ? LibraryAction::Unfeature : LibraryAction::Feature, item.map});
        if (p.button("remove", 2 * stride, 568, stride - 8, "REMOVE", false, enabled))
            confirm_ = LibraryAction::Remove;
    }
    return LibraryChoice::None;
}

void draw_library_feedback(const NetClient& net) {
    const auto& feedback = net.library().feedback();
    if (feedback.empty())
        return;
    const auto display = ImGui::GetIO().DisplaySize;
    const float scale = std::min(ui::scale(), display.x / 600);
    const ImVec2 center{display.x / 2, display.y * 0.15f};
    const float half = ui::measure(18 * scale, feedback, true).x / 2 + 16 * scale;
    auto* draw = ImGui::GetForegroundDrawList();
    draw->AddRectFilled({center.x - half, center.y - 21 * scale},
                        {center.x + half, center.y + 21 * scale}, ui::ink);
    ui::text(draw, center, 18 * scale, ui::accent, feedback, {0.5f, 0.5f}, true);
}

}  // namespace game
