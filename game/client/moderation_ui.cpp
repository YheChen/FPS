#include "game/client/moderation_ui.h"

#include <imgui.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <format>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "game/client/moderation_state.h"
#include "game/client/net_client.h"
#include "game/client/scoreboard.h"
#include "game/client/ui.h"
#include "game/shared/protocol.h"

namespace game {
namespace {

constexpr std::array kReasons{"CHEATING", "ABUSE", "OFFENSIVE NAME", "OTHER"};
constexpr std::array kPages{"PLAYERS", "REPORTS", "BANS", "MAPS"};
constexpr std::array kActions{"WARN", "KICK", "MUTE", "BAN IP", "BAN PROFILE"};
constexpr std::array kDurations{"10 MIN", "1 HOUR", "1 DAY", "7 DAYS"};
constexpr std::array<std::uint16_t, 4> kMinutes{10, 60, 1440, 10080};

// Keep all of a report accessible on small screens, including long
// unbroken tokens such as a replay reference or profile hash.
std::vector<std::string_view> wrap(std::string_view text, float size, float width) {
    std::vector<std::string_view> lines;
    while (!text.empty()) {
        std::size_t end = 0;
        while (end < text.size()) {
            std::size_t next = end + 1;
            while (next < text.size() && (static_cast<unsigned char>(text[next]) & 0xc0) == 0x80)
                ++next;
            if (end && ui::measure(size, text.substr(0, next)).x > width)
                break;
            end = next;
        }
        if (end < text.size()) {
            const auto space = text.substr(0, end).rfind(' ');
            if (space != std::string_view::npos)
                end = space + 1;
        }
        lines.push_back(text.substr(0, end));
        text.remove_prefix(end);
    }
    return lines;
}

}  // namespace

struct ModerationScreen::Panel {
    ImDrawList* draw;
    ImVec2 origin;
    float scale;
    float width;

    ImVec2 at(float x, float y) const { return {origin.x + scale * x, origin.y + scale * y}; }

    void label(float x, float y, float size, float space, ImU32 color, std::string_view value,
               bool bold = false, bool centered = false) const {
        const auto extent = ui::measure(size * scale, value, bold);
        const float fit = std::min(1.0f, space * scale / std::max(1.0f, extent.x));
        ui::text(draw, at(x, y), size * scale * fit, color, value, {centered ? 0.5f : 0.0f, 0.5f},
                 bold);
    }

    // Server strings are drawn as text only. ImGui identifiers are local,
    // so two identical names or a name containing "##" remain distinct.
    bool button(const char* id, float x, float y, float w, std::string_view value,
                bool selected = false, bool enabled = true, float h = 42) const {
        const auto a = at(x, y - h / 2);
        const auto b = at(x + w, y + h / 2);
        ImGui::SetCursorScreenPos(a);
        ImGui::BeginDisabled(!enabled);
        const bool pressed =
            ImGui::InvisibleButton(id, {w * scale, h * scale}, ImGuiButtonFlags_EnableNav);
        ImGui::EndDisabled();
        const bool hot = enabled && (ImGui::IsItemHovered() || ImGui::IsItemFocused());
        if (enabled && ImGui::IsItemHovered())
            ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        const bool active = selected && enabled;
        draw->AddRectFilled(a, b, active ? ui::accent : ui::panel);
        draw->AddRect(a, b, hot ? ui::white : ui::line);
        label(x + w / 2, y, 19, w - 12,
              active    ? ui::ink
              : enabled ? ui::white
                        : ui::muted,
              value, true, true);
        return pressed;
    }

    std::size_t choices(const char* id, float y, std::span<const char* const> labels,
                        std::size_t selected) const {
        const float stride = (width + 6) / static_cast<float>(labels.size());
        ImGui::PushID(id);
        for (std::size_t i = 0; i < labels.size(); ++i) {
            ImGui::PushID(static_cast<int>(i));
            if (button("choice", static_cast<float>(i) * stride, y, stride - 6, labels[i],
                       selected == i))
                selected = i;
            ImGui::PopID();
        }
        ImGui::PopID();
        return selected;
    }

    ReportReason reasons(float y, ReportReason current) const {
        return static_cast<ReportReason>(
            choices("reason", y, kReasons, static_cast<std::size_t>(current)));
    }
};

void ModerationScreen::draw(ImVec2 origin, float scale, NetClient& net) {
    const Panel panel{ImGui::GetWindowDrawList(), origin, scale,
                      std::min(760.0f, (ImGui::GetIO().DisplaySize.x - 2 * origin.x) / scale)};
    const auto& state = net.moderation();
    if (admin_ && !state.admin())
        *this = {};
    if (state.admin() && !admin_ &&
        (net.spectator() ||
         panel.button("admin", panel.width - 123, 130, 123, "ADMIN", false, !state.busy()))) {
        *this = {};
        admin_ = true;
        load(net, RemoteAction::Players, 0);
    } else if (admin_ && !net.spectator() &&
               panel.button("report", panel.width - 123, 130, 123, "REPORT", false,
                            !state.busy())) {
        *this = {};
    }

    panel.label(0, 130, 42, panel.width - 132, ui::white,
                admin_ ? "SERVER ADMIN" : "REPORT A PLAYER", true);
    if (admin_)
        browse(panel, net);
    else if (!net.spectator())
        report(panel, net);
}

void ModerationScreen::report(const Panel& panel, NetClient& net) {
    const auto& state = net.moderation();
    const auto w = panel.width;
    std::vector<std::uint8_t> ids;
    for (const auto& [id, player] : net.players())
        if (id != net.my_id() && !player.bot && player.peer != 0 && !player.name.empty())
            ids.push_back(id);
    if (revision_ != state.roster_revision()) {
        target_.reset();
        revision_ = state.roster_revision();
    }
    if (ids.empty()) {
        panel.label(0, 227, 22, w, ui::muted, "No other human players in this match.");
        return;
    }
    panel.label(0, 181, 19, w, ui::muted,
                "Choose a player by their scoreboard number, then pick a reason.");
    constexpr std::size_t rows = 4;
    const auto last = (ids.size() - 1) / rows;
    roster_page_ = std::min(roster_page_, last);
    const auto first = roster_page_ * rows;
    bool visible = false;
    for (std::size_t i = first; i < std::min(first + rows, ids.size()); ++i) {
        const auto id = ids[i];
        ImGui::PushID(static_cast<int>(id));
        const auto name =
            std::format("{}  {}", PlayerShortcut{id}.label(), net.players().at(id).name);
        if (panel.button("target", 0, 232 + 54 * static_cast<float>(i - first), w, name,
                         target_ == id, true, 46))
            target_ = id;
        visible = visible || target_ == id;
        ImGui::PopID();
    }
    // A new player can shift an existing choice off the visible page.
    if (!visible)
        target_.reset();
    if (last) {
        if (panel.button("previous", 0, 452, 108, "PREV", false, roster_page_ != 0)) {
            --roster_page_;
            target_.reset();
        }
        if (panel.button("next", w - 108, 452, 108, "NEXT", false, roster_page_ < last)) {
            ++roster_page_;
            target_.reset();
        }
        panel.label(w / 2, 452, 19, w - 230, ui::muted,
                    std::format("{} / {}", roster_page_ + 1, last + 1), false, true);
    }
    reason_ = panel.reasons(514, reason_);
    if (panel.button("send", 0, 577, w, state.busy() ? "SENDING..." : "SEND REPORT", true,
                     target_.has_value() && !state.busy(), 51) &&
        net.report_player(*target_, reason_)) {
        target_.reset();
        reason_ = ReportReason::Other;
    }
    panel.label(0, 628, 17, w, ui::muted,
                "One report every 30 seconds. The server includes the player's recent chat.");
}

void ModerationScreen::load(NetClient& net, RemoteAction page, std::uint32_t index) {
    if (net.request_admin({page, index})) {
        selected_.reset();
        page_ = page;
        index_ = index;
    }
}

void ModerationScreen::browse(const Panel& panel, NetClient& net) {
    const auto& state = net.moderation();
    const float w = panel.width;
    const auto next = static_cast<RemoteAction>(
        panel.choices("pages", 190, kPages, static_cast<std::size_t>(page_)));
    if (next != page_ && !state.busy()) {
        load(net, next, 0);
        return;
    }
    const auto& page = state.page();
    if (!page || page->page != page_ || page->index != index_) {
        if (panel.button("refresh", 0, 288, w, state.busy() ? "LOADING..." : "REFRESH", false,
                         !state.busy()))
            load(net, page_, index_);
        return;
    }
    if (selected_) {
        for (const auto& item : page->items)
            if (*selected_ == item.id) {
                review(panel, net, item);
                return;
            }
        selected_.reset();
    }

    if (page->items.empty())
        panel.label(0, 265, 22, w, ui::muted, "No entries on this page.");
    for (std::size_t i = 0; i < page->items.size(); ++i) {
        const auto& item = page->items[i];
        ImGui::PushID(static_cast<int>(i));
        const auto title = page_ == RemoteAction::Players
                               ? std::format("#{}   {}", item.id, item.title)
                               : item.title;
        if (panel.button("open", 0, 262 + static_cast<float>(i) * 67, w, title, false, true, 57)) {
            selected_ = item.id;
            action_ = duration_ = detail_page_ = 0;
            reason_ = ReportReason::Other;
        }
        ImGui::PopID();
    }
    panel.label(w / 2, 520, 18, w, ui::muted, std::format("PAGE {}", index_ + 1), true, true);
    if (panel.button("prev", 0, 566, 108, "PREV", false, index_ != 0))
        load(net, page_, index_ - 1);
    else if (panel.button("next", w - 108, 566, 108, "NEXT", false,
                          page->more && index_ < kLastAdminPage))
        load(net, page_, index_ + 1);
    else if (panel.button("refresh", 117, 566, w - 234, "REFRESH"))
        load(net, page_, index_);
    panel.label(0, 625, 18, w, ui::muted, "Select an entry to review details and actions.");
}

void ModerationScreen::review(const Panel& panel, NetClient& net, const AdminItem& item) {
    const float w = panel.width;
    const bool busy = net.moderation().busy();
    if (panel.button("back", w - 86, 244, 86, "BACK", false, !busy, 36)) {
        selected_.reset();
        return;
    }
    const auto title =
        page_ == RemoteAction::Players ? std::format("#{}   {}", item.id, item.title) : item.title;
    panel.label(0, 244, 22, w - 98, ui::accent, title, true);

    const auto lines = wrap(item.detail, 17 * panel.scale, w * panel.scale);
    constexpr std::size_t rows = 5;
    // Resizing changes the number of wrapped lines.
    const auto last = lines.empty() ? std::size_t{0} : (lines.size() - 1) / rows;
    detail_page_ = std::min(detail_page_, last);
    const auto first = detail_page_ * rows;
    for (auto i = first; i < std::min(first + rows, lines.size()); ++i)
        panel.label(0, 277 + 19 * static_cast<float>(i - first), 17, w, ui::white, lines[i]);
    if (last) {
        if (panel.button("earlier", 0, 390, 110, "PREV", false, detail_page_ > 0, 32))
            --detail_page_;
        if (panel.button("later", w - 110, 390, 110, "NEXT", false, detail_page_ < last, 32))
            ++detail_page_;
        panel.label(w / 2, 390, 17, w - 225, ui::muted,
                    std::format("DETAILS  {} / {}", detail_page_ + 1, last + 1), true, true);
    }

    if (busy) {
        panel.label(w / 2, 603, 20, w, ui::muted, "SENDING...", true, true);
        return;
    }
    AdminRequestMsg request{};
    request.target = item.id;
    std::string confirm;
    switch (page_) {
        case RemoteAction::Players: {
            action_ = panel.choices("action", 439, kActions, action_);
            request.action =
                static_cast<RemoteAction>(static_cast<std::size_t>(RemoteAction::Warn) + action_);
            if (request.action == RemoteAction::Mute) {
                confirm = "TOGGLE MUTE";
                panel.label(0, 498, 18, w, ui::muted,
                            "Switch chat and voice mute for this connection.");
                break;
            }
            reason_ = panel.reasons(490, reason_);
            request.reason = reason_;
            if (request.action == RemoteAction::Ban || request.action == RemoteAction::BanProfile) {
                duration_ = panel.choices("duration", 541, kDurations, duration_);
                request.minutes = kMinutes[duration_];
            }
            confirm = request.action == RemoteAction::Ban ? "BAN IP AND LINKED PROFILE"
                                                          : kActions[action_];
            break;
        }
        case RemoteAction::Reports:
            request.action = RemoteAction::Resolve;
            confirm = "RESOLVE REPORT";
            panel.label(0, 510, 18, w, ui::muted,
                        "Use Players to take action. Resolving closes the report.");
            break;
        case RemoteAction::Bans:
            request.action = RemoteAction::Unban;
            confirm = "UNBAN";
            break;
        case RemoteAction::Maps:
            request.action = RemoteAction::Map;
            confirm = "CHANGE MAP";
            panel.label(0, 510, 18, w, ui::muted, "Changes the map in the main public room.");
            break;
        default:
            return;
    }
    if (panel.button("apply", 0, 603, w, "CONFIRM  " + confirm, true, true, 52))
        net.request_admin(request);
}

void draw_moderation_feedback(const ModerationState& state, bool in_menu) {
    if (state.feedback().empty())
        return;
    const auto display = ImGui::GetIO().DisplaySize;
    const float scale = std::min({ui::scale(), display.x / 520, display.y / 720});
    const float width = std::min(650 * scale, display.x * 0.92f);
    const float y = in_menu ? display.y - 32 * scale : display.y * 0.74f;
    const ImVec2 center{display.x / 2, y};
    const ImVec2 a{center.x - width / 2, y - 23 * scale};
    const ImVec2 b{center.x + width / 2, y + 23 * scale};
    auto* draw = ImGui::GetForegroundDrawList();
    draw->AddRectFilled(a, b, ui::ink);
    draw->AddRect(a, b, ui::accent);
    const float extent = ui::measure(20 * scale, state.feedback(), true).x;
    const float fit = std::min(1.0f, (width - 20 * scale) / std::max(extent, 1.0f));
    ui::text(draw, center, 20 * scale * fit, ui::white, state.feedback(), {0.5f, 0.5f}, true);
}

}  // namespace game
