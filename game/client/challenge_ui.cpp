#include "game/client/challenge_ui.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <format>
#include <string>
#include <string_view>

#include "game/client/ui.h"

namespace game {
namespace {

using namespace ui;

struct Panel {
    ImDrawList* draw;
    ImVec2 origin;
    float s;

    ImVec2 at(float x, float y) const { return {origin.x + x * s, origin.y + y * s}; }

    void label(float x, float y, float size, ImU32 color, std::string_view value, float limit,
               float align = 0, bool bold = true) const {
        const float width = measure(size * s, value, bold).x;
        const float fit = width > limit * s ? limit * s / width : 1.0f;
        text(draw, at(x, y), size * s * fit, color, value, {align, 0.5f}, bold);
    }

    void titles(float x, float y, float width, std::string_view tally, std::uint8_t active) const {
        label(x, y, 18, white, "SCOREBOARD TITLES", 180);
        label(x + width, y, 18, muted, tally, width - 185, 1);
        const float step = (width + 6) / static_cast<float>(kBadgeThresholds.size());
        for (std::size_t i = 0; i < kBadgeThresholds.size(); ++i) {
            const float left = x + step * static_cast<float>(i);
            const auto badge = static_cast<std::uint8_t>(i + 1);
            const bool equipped = badge == active;
            draw->AddRectFilled(at(left, y + 17), at(left + step - 6, y + 48),
                                equipped ? kTitleColor : panel, 2 * s);
            label(left + (step - 6) / 2, y + 32, 17,
                  equipped         ? ink
                  : badge < active ? kTitleColor
                                   : muted,
                  std::format("{}   {}", kBadgeThresholds[i], badge_name(badge)), step - 12, 0.5f);
        }
    }

    void objective(float x, float y, float width, float height, const ChallengeDefinition& def,
                   std::uint16_t count, std::uint32_t earned = 0) const {
        const bool complete = count == def.goal;
        const bool large = height > 70;
        const float edge = x + width;
        const float pad = large ? 18.0f : 12.0f;
        const float mid = y + height * 0.29f;
        const float bar = large ? 6.0f : 3.0f;
        draw->AddRectFilled(at(x, y), at(edge, y + height), panel, 2 * s);
        const auto state = earned     ? std::format("EARNED {}", challenge_date(earned))
                           : complete ? std::string("COMPLETE")
                                      : std::format("{} / {}", count, def.goal);
        label(x + pad, mid, large ? 27.0f : 21.0f, white, def.title, width - 208);
        label(edge - pad - 78, mid, large ? 21.0f : 17.0f, complete ? kTitleColor : muted, state,
              105, 1);
        label(edge - pad, mid, large ? 21.0f : 17.0f, accent, std::format("+{} XP", def.xp), 70, 1);
        label(x + pad, y + height * 0.66f, large ? 19.0f : 16.0f, muted, def.description,
              width - 2 * pad, 0, false);
        draw->AddRectFilled(at(x, y + height - bar), at(edge, y + height), line);
        if (count) {
            const float fraction = static_cast<float>(count) / def.goal;
            draw->AddRectFilled(at(x, y + height - bar), at(x + width * fraction, y + height),
                                complete ? kTitleColor : accent);
        }
    }
};

}  // namespace

std::size_t ChallengeScreen::draw(ImVec2 origin, float s, const ChallengeProgress& progress,
                                  bool solo) {
    const Panel p{ImGui::GetWindowDrawList(), origin, s};
    const float available = (ImGui::GetIO().DisplaySize.x - 2 * origin.x) / s;
    // Use the menu's single column on phones, with five rather than ten
    // achievements per page. All six rotating objectives always fit together.
    const bool wide = available >= 844;
    const float width = wide ? std::min(540.0f, (available - 24) / 2) : 404.0f;
    const float next = width + 24;
    p.label(404, 120, 18, muted, std::format("{} UTC", challenge_date(progress.day)), 140, 1);
    p.label(0, 157, 17, solo ? accent : muted,
            solo ? "Public only   /   Waiting for 2 humans   /   No bot kills"
                 : "Public matches only   /   2+ humans   /   No bot kills",
            404, 0, false);
    const auto total = std::count_if(progress.earned.begin(), progress.earned.end(),
                                     [](auto date) { return date != 0; });
    const auto tally = std::format("{} / {} ACHIEVEMENTS", total, kAchievementCount);
    if (wide || !achievements)
        p.titles(wide ? next : 0.0f, wide ? 156.0f : 594.0f, width, tally,
                 challenge_badge(progress));
    if (!achievements) {
        for (std::size_t i = 0; i < kChallengeCount; ++i) {
            const bool weekly = i >= kDailyCount;
            const auto row = weekly ? i - kDailyCount : i;
            const float x = wide && weekly ? next : 0.0f;
            const float y = wide ? 248.0f : weekly ? 419.0f : 236.0f;
            if (row == 0) {
                p.label(x, y, wide ? 27.0f : 19.0f, accent, weekly ? "WEEKLY" : "DAILY", 128);
                p.label(x + width, y, wide ? 17.0f : 15.0f, muted,
                        weekly ? "Resets Monday at 00:00 UTC" : "Resets at 00:00 UTC", width - 130,
                        1, false);
            }
            const float top =
                y + (wide ? 25.0f : 14.0f) + (wide ? 105.0f : 52.0f) * static_cast<float>(row);
            p.objective(x, top, width, wide ? 94.0f : 47.0f, challenge_definition(progress.day, i),
                        progress.challenges[i]);
        }
        return 0;
    }

    constexpr std::size_t rows = 5;
    const std::size_t count = wide ? 2 * rows : rows;
    const auto pages = (kAchievementCount + count - 1) / count;
    page = std::min(page, pages - 1);
    p.label(0, 241, 20, accent, wide ? "LIFETIME PROGRESS" : tally, 240);
    p.label(width, 241, 18, muted, std::format("PAGE {} / {}", page + 1, pages), 145, 1);
    for (std::size_t i = 0; i < count && page * count + i < kAchievementCount; ++i) {
        const auto slot = page * count + i;
        p.objective(i < rows ? 0.0f : next, 262 + 66 * static_cast<float>(i % rows), width, 59,
                    achievement_definition(slot), progress.achievements[slot],
                    progress.earned[slot]);
    }
    return pages;
}

float draw_challenge_notice(ImDrawList* draw, ImVec2 origin, float s,
                            const ChallengeNotice& notice) {
    const Panel p{draw, origin, s};
    draw->AddRectFilled(p.at(-254, 0), p.at(0, 54), panel, 2 * s);
    draw->AddRectFilled(p.at(-254, 0), p.at(-250, 54), accent);
    p.label(-238, 15, 16, accent, notice.category, 220);
    p.label(-238, 36, 23, notice.xp ? white : kTitleColor, notice.title, 154);
    if (notice.xp)
        p.label(-12, 36, 18, accent, std::format("+{} XP", notice.xp), 70, 1);
    return 60 * s;
}

void draw_challenge_banner(ImDrawList* draw, const ChallengeNotice& notice) {
    // Results can fill almost the entire height with sixteen players.
    const auto display = ImGui::GetIO().DisplaySize;
    const float s = std::min({ui::scale(), display.x / 380, display.y / 840});
    const Panel p{draw, {display.x / 2, 0}, s};
    const auto reward = notice.xp ? std::format("   +{} XP", notice.xp) : std::string{};
    draw->AddRectFilled(p.at(-184, 0), p.at(184, 26), accent);
    p.label(0, 13, 17, ink, std::format("{}   /   {}{}", notice.category, notice.title, reward),
            350, 0.5f);
}

}  // namespace game
