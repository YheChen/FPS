#include "game/client/theater.h"

#include <imgui.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <format>
#include <string>
#include <string_view>
#include <utility>

#include "game/client/client_args.h"
#include "game/client/mode_display.h"
#include "game/client/ui.h"
#include "game/shared/player_movement.h"

#if defined(__EMSCRIPTEN__)
#include <emscripten/emscripten.h>
#endif

namespace game {
namespace {

#if defined(__EMSCRIPTEN__)
// One outstanding request. A cancelled promise can only modify its own job.
// Read incrementally so a missing or bogus Content-Length cannot bypass the
// cap. No pointers into a growing WASM heap survive across awaits.
// clang-format off
EM_JS(void, fps_replay_get, (const char* host, int port, const char* path, int cap), {
    const job = { controller: new AbortController(), size: 0 };
    Module.replayJob = job;
    const address = UTF8ToString(host);
    const route = UTF8ToString(path);
    const timeout = setTimeout(() => job.controller.abort(), 30000);
    (async () => {
        try {
            const url = new URL(address.includes('://') ? address.replace(/^rtc/, 'ws') :
                                'ws://' + address + ':' + port);
            if ((url.protocol !== 'ws:' && url.protocol !== 'wss:') || url.username || url.password)
                throw Error();
            const origin = url.origin.replace(/^ws/, 'http');
            const response = await fetch(origin + route, {
                signal: job.controller.signal, credentials: 'omit', redirect: 'error', cache: 'no-store'
            });
            if (!response.ok || Number(response.headers.get('Content-Length')) > cap)
                throw Error();
            const reader = response.body.getReader();
            job.bytes = new Uint8Array(cap);
            let size = 0;
            for (;;) {
                const {done, value} = await reader.read();
                if (done) break;
                if (size + value.length > cap) throw Error();
                job.bytes.set(value, size);
                size += value.length;
            }
            job.size = size || -1;
        } catch {
            job.controller.abort();
            job.size = -1;
        } finally {
            clearTimeout(timeout);
        }
    })();
});
EM_JS(int, fps_replay_poll, (char* out), {
    const job = Module.replayJob;
    if (out) HEAPU8.set(job.bytes.subarray(0, job.size), out);
    return job.size;
});
EM_JS(void, fps_replay_cancel, (), {
    if (Module.replayJob) Module.replayJob.controller.abort();
    Module.replayJob = null;
});
// clang-format on
#endif

using namespace ui;
constexpr ImVec2 kCenter{0.5f, 0.5f};
constexpr ImVec2 kLeft{0, 0.5f};
constexpr ImVec2 kRight{1, 0.5f};
constexpr ImU32 kObjective = IM_COL32(92, 218, 246, 255);
constexpr ImU32 kField = IM_COL32(36, 47, 60, 240);
constexpr ImU32 kHover = IM_COL32(58, 75, 94, 250);

std::string duration(std::uint32_t ticks) {
    const auto seconds = ticks / static_cast<std::uint32_t>(kTickRate);
    return std::format("{}:{:02}", seconds / 60, seconds % 60);
}

// IDs are UTC milliseconds. Chrono's calendar arithmetic is available even
// where timezone databases are not (the browser build).
std::string recorded_at(std::string_view id) {
    using namespace std::chrono;
    std::int64_t ms = 0;
    std::from_chars(id.data(), id.data() + id.size(), ms);
    const sys_time<milliseconds> time{milliseconds{ms}};
    const auto date = floor<days>(time);
    const year_month_day ymd{date};
    const hh_mm_ss hms{time - date};
    return std::format("{:04}-{:02}-{:02}  {:02}:{:02} UTC", static_cast<int>(ymd.year()),
                       static_cast<unsigned>(ymd.month()), static_cast<unsigned>(ymd.day()),
                       hms.hours().count(), hms.minutes().count());
}

struct Panel {
    ImDrawList* draw;
    ImVec2 origin;
    float s;

    ImVec2 at(float x, float y) const { return {origin.x + x * s, origin.y + y * s}; }

    bool button(float x, float y, float width, const char* label, bool selected = false,
                bool nav = false) const {
        ImGui::SetCursorScreenPos(at(x, y));
        const bool pressed = ImGui::InvisibleButton(label, {width * s, 34 * s},
                                                    nav ? ImGuiButtonFlags_EnableNav : 0);
        const bool hot = ImGui::IsItemHovered() || ImGui::IsItemFocused();
        if (hot)
            ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        draw->AddRectFilled(at(x, y), at(x + width, y + 34),
                            selected ? accent
                            : hot    ? kHover
                                     : kField,
                            2 * s);
        text(draw, at(x + width / 2, y + 17), 18 * s,
             selected ? ink
             : hot    ? accent
                      : white,
             label, kCenter, true);
        return pressed;
    }
};

}  // namespace

void Theater::cancel() {
#if defined(__EMSCRIPTEN__)
    fps_replay_cancel();
#else
    archive_.reset();
#endif
    fetching_ = false;
}

void Theater::refresh(const char* address) {
    cancel();
    entries_.clear();
    page_ = 0;
#if defined(__EMSCRIPTEN__)
    address_ = address;
#else
    (void)address;
    archive_.emplace("replays");
#endif
    request({});
}

void Theater::request(std::string id) {
    requested_id_ = std::move(id);
    message_.clear();
    fetching_ = true;
#if defined(__EMSCRIPTEN__)
    std::uint16_t port = 7777;
    const auto host = server_host(address_, port);
    const bool listing = requested_id_.empty();
    const std::string route = listing ? "/replays.json" : "/replays/" + requested_id_;
    fps_replay_get(host.c_str(), port, route.c_str(),
                   static_cast<int>(listing ? kMaxListingBytes : kMaxReplayBytes));
#else
    receive(requested_id_.empty() ? archive_->list_json()
                                  : archive_->download(requested_id_).value_or(""));
#endif
}

void Theater::receive(const std::string& body) {
    fetching_ = false;
    if (requested_id_.empty()) {
        if (auto matches = parse_recent_matches(body))
            entries_ = std::move(*matches);
        else
            message_ = "Could not load recent matches. Try Refresh.";
        return;
    }
    if (body.empty()) {
        message_ = "Replay unavailable. Refresh the list.";
        return;
    }
    loaded_ = decode_replay({reinterpret_cast<const std::uint8_t*>(body.data()), body.size()});
    if (!loaded_) {
        message_ = "Outdated or damaged replay.";
        for (auto& match : entries_)
            if (match.id == requested_id_)
                match.playable = false;
    }
}

Replay Theater::take_replay() {
    Replay result = std::move(*loaded_);
    loaded_.reset();
    return result;
}

bool Theater::library(float x, float y, float s) {
#if defined(__EMSCRIPTEN__)
    if (fetching_) {
        const int size = fps_replay_poll(nullptr);
        if (size != 0) {
            std::string body(static_cast<std::size_t>(std::max(size, 0)), '\0');
            if (size > 0)
                fps_replay_poll(body.data());
            fps_replay_cancel();
            receive(body);
        }
    }
#endif
    if (loaded_)
        return true;

    auto* draw = ImGui::GetWindowDrawList();
    const Panel p{draw, {x, y}, s};
#if defined(__EMSCRIPTEN__)
    std::string_view hint = "Public matches   /   Newest first";
#else
    std::string_view hint = "Local replays   /   Newest first";
#endif
    if (fetching_)
        hint = requested_id_.empty() ? "Loading matches..." : "Downloading replay...";
    else if (!message_.empty())
        hint = message_;
    else if (entries_.empty())
        hint = "No completed matches yet.";
    text(draw, p.at(0, 175), 18 * s, message_.empty() ? muted : danger, hint, kLeft);
    constexpr std::size_t rows = 5;
    const auto pages = (entries_.size() + rows - 1) / rows;
    ImGui::BeginDisabled(fetching_);
    for (std::size_t i = 0; i < rows && page_ * rows + i < entries_.size(); ++i) {
        const auto& m = entries_[page_ * rows + i];
        const float top = 196 + 68 * static_cast<float>(i);
        ImGui::SetCursorScreenPos(p.at(0, top));
        ImGui::BeginDisabled(!m.playable);
        const bool pressed =
            ImGui::InvisibleButton(m.id.c_str(), {404 * s, 61 * s}, ImGuiButtonFlags_EnableNav);
        const bool hot = ImGui::IsItemHovered() || ImGui::IsItemFocused();
        ImGui::EndDisabled();
        if (hot)
            ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        draw->AddRectFilled(p.at(0, top), p.at(404, top + 61), hot ? kHover : kField, 2 * s);
        auto map = std::string_view{m.map};
        if (const auto slash = map.rfind('/'); slash != map.npos)
            map.remove_prefix(slash + 1);
        const auto title = m.playable ? std::format("{}   /   {}", mode_display(m.mode).menu,
                                                    map.substr(0, map.rfind('.')))
                                      : "Outdated or damaged replay";
        draw->PushClipRect(p.at(0, top), p.at(314, top + 61), true);
        text(draw, p.at(14, top + 18), 21 * s, m.playable ? white : muted, title, kLeft, true);
        text(draw, p.at(14, top + 42), 16 * s, muted, recorded_at(m.id), kLeft);
        draw->PopClipRect();
        text(draw, p.at(389, top + 18), 18 * s, m.playable ? accent : danger,
             m.playable ? "WATCH" : "UNPLAYABLE", kRight, true);
        if (m.playable)
            text(draw, p.at(389, top + 42), 17 * s, muted, duration(m.ticks), kRight);
        if (pressed)
            request(m.id);
    }
    if (pages > 1) {
        if (page_ > 0 && p.button(0, 543, 110, "NEWER", false, true))
            --page_;
        if (page_ + 1 < pages && p.button(294, 543, 110, "OLDER", false, true))
            ++page_;
        text(draw, p.at(202, 560), 18 * s, white, std::format("{} / {}", page_ + 1, pages),
             kCenter);
    }
    ImGui::EndDisabled();
    return loaded_.has_value();
}

bool Theater::draw(const Replay& replay, std::uint32_t tick, const ReplayNames& names,
                   const eng::InputState& input) {
    update(replay, tick, names, input);
    const auto display = ImGui::GetIO().DisplaySize;
    const float s = std::min({scale(), display.x / 824, display.y / 420});
    if (s <= 0)
        return false;
    const ImVec2 origin{display.x / 2 - 400 * s, display.y - 142 * s};
    ImGui::SetNextWindowPos(origin);
    ImGui::SetNextWindowSize({800 * s, 126 * s});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2{0, 0});
    ImGui::Begin("##theater", nullptr,
                 ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoMove |
                     ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoNav);
    auto* draw = ImGui::GetWindowDrawList();
    const Panel p{draw, origin, s};
    const bool finished = tick == replay.end_tick && !seek;
    text(draw, p.at(16, 24), 21 * s, accent,
         finished ? "END"
         : paused ? "PAUSED"
                  : "REPLAY",
         kLeft, true);
    text(draw, p.at(96, 24), 19 * s, white,
         std::format("{}  /  {}", duration(tick - replay.start_tick),
                     duration(replay.end_tick - replay.start_tick)),
         kLeft);
    text(draw, p.at(240, 24), 17 * s, danger, "KILLS", kLeft, true);
    text(draw, p.at(294, 24), 17 * s, kObjective, "OBJECTIVES", kLeft, true);
    if (view == ReplayView::Free) {
        text(draw, p.at(704, 24), 18 * s, muted, "Hold right mouse to fly", kRight);
    } else {
        if (p.button(400, 7, 38, "<"))
            cycle(names, -1);
        if (p.button(666, 7, 38, ">"))
            cycle(names, 1);
        const auto& player = names[static_cast<std::size_t>(follow)];
        const auto label =
            player.empty() ? "Waiting for player" : std::format("#{}   {}", follow + 1, player);
        draw->PushClipRect(p.at(440, 0), p.at(664, 44), true);
        text(draw, p.at(552, 24), 19 * s, white, label, kCenter, true);
        draw->PopClipRect();
    }
    const bool open_menu = p.button(716, 7, 68, "MENU");

    // Dragging previews a destination. Rebuild the match just once, on release.
    const auto x_at = [&](std::uint32_t position) {
        return 16 + 768 * static_cast<float>(position - replay.start_tick) /
                        static_cast<float>(std::max(1u, replay.end_tick - replay.start_tick));
    };
    ImGui::SetCursorScreenPos(p.at(8, 42));
    const bool pressed = ImGui::InvisibleButton("timeline", {784 * s, 33 * s});
    const bool preview = ImGui::IsItemHovered() || ImGui::IsItemActive();
    const float mouse_x = (ImGui::GetMousePos().x - origin.x) / s;
    const float fraction = (mouse_x - 16) / 768;
    if (pressed)
        seek = timeline_tick(replay, fraction);

    const float cursor = x_at(tick);
    draw->AddRectFilled(p.at(16, 56), p.at(784, 61), line);
    draw->AddRectFilled(p.at(16, 56), p.at(cursor, 61), accent);
    // Marks come sorted. Merge dense runs on each track to keep the draw
    // list bounded even for the maximum legal number of events.
    float last_kill = -10;
    float last_objective = -10;
    float nearest = 4;
    const ReplayMark* hovered = nullptr;
    for (const auto& mark : replay.marks) {
        const float x = x_at(mark.tick);
        if (preview && std::abs(mouse_x - x) < nearest) {
            nearest = std::abs(mouse_x - x);
            hovered = &mark;
        }
        float& last = mark.kill ? last_kill : last_objective;
        if (x - last < 3)
            continue;
        last = x;
        if (mark.kill)
            draw->AddRectFilled(p.at(x - 1, 47), p.at(x + 1, 55), danger);
        else
            draw->AddTriangleFilled(p.at(x, 62), p.at(x - 4, 69), p.at(x + 4, 69), kObjective);
    }
    draw->AddCircleFilled(p.at(cursor, 58), 6 * s, white);
    if (preview) {
        ImGui::SetMouseCursor(ImGuiMouseCursor_Hand);
        const auto target = timeline_tick(replay, fraction);
        const float x = x_at(target);
        draw->AddLine(p.at(x, 45), p.at(x, 72), white, 2 * s);
        auto tooltip = "Seek to " + duration(target - replay.start_tick);
        if (hovered) {
            tooltip += hovered->kill ? "\nKill" : "\nObjective";
            if (hovered->player != kNoPlayer)
                tooltip += std::format(" by #{}", hovered->player + 1);
            tooltip += " at " + duration(hovered->tick - replay.start_tick);
        }
        ImGui::SetTooltip("%s", tooltip.c_str());
    }

    if (p.button(16, 79, 72, finished || paused ? "PLAY" : "PAUSE", true))
        toggle(replay, tick);
    if (p.button(92, 79, 82, "RESTART")) {
        seek = replay.start_tick;
        if (finished)
            paused = false;
    }
    if (p.button(178, 79, 58, "STEP") && !seek && !finished) {
        paused = true;
        seek = tick + 1;
    }

    constexpr std::array rates{0.25f, 0.5f, 1.0f, 2.0f, 4.0f};
    constexpr std::array labels{"0.25x", "0.5x", "1x", "2x", "4x"};
    for (std::size_t i = 0; i < rates.size(); ++i)
        if (p.button(267 + 54 * static_cast<float>(i), 79, 50, labels[i], speed == rates[i]))
            speed = rates[i];

    if (p.button(564, 79, 72, "FIRST", view == ReplayView::First))
        view = ReplayView::First;
    if (p.button(640, 79, 72, "THIRD", view == ReplayView::Third))
        view = ReplayView::Third;
    if (p.button(716, 79, 68, "FREE", view == ReplayView::Free))
        view = ReplayView::Free;
    ImGui::End();
    ImGui::PopStyleVar();

    if (seek && *seek > replay.start_tick && (*seek < tick || *seek - tick > 1)) {
        const Panel progress{
            ImGui::GetForegroundDrawList(), {display.x / 2 - 190 * s, display.y / 2 - 36 * s}, s};
        const float ratio = tick > *seek ? 0.0f
                                         : static_cast<float>(tick - replay.start_tick) /
                                               static_cast<float>(*seek - replay.start_tick);
        progress.draw->AddRectFilled(progress.at(0, 0), progress.at(380, 72), panel, 3 * s);
        text(progress.draw, progress.at(16, 25), 21 * s, white,
             "Seeking to " + duration(*seek - replay.start_tick), kLeft);
        text(progress.draw, progress.at(364, 25), 21 * s, accent,
             std::format("{:.0f}%", ratio * 100), kRight, true);
        progress.draw->AddRectFilled(progress.at(16, 48), progress.at(364, 54), line);
        progress.draw->AddRectFilled(progress.at(16, 48), progress.at(16 + 348 * ratio, 54),
                                     accent);
    }
    if (!error.empty()) {
        auto* fg = ImGui::GetForegroundDrawList();
        fg->AddRectFilled(p.at(0, -44), p.at(800, -6), panel);
        text(fg, p.at(400, -25), 20 * s, danger, error, kCenter);
    }
    return open_menu;
}

}  // namespace game
