#include "game/client/match_audio.h"

#include <imgui.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

#include "engine/core/log.h"
#include "game/client/net_client.h"
#include "game/client/replay_session.h"
#include "game/client/settings.h"
#include "game/client/ui.h"
#include "game/client/weapon_controls.h"
#include "game/shared/attachments.h"
#include "game/shared/objectives.h"

namespace game {

void HordeAudio::update(NetClient* net, const ReplaySession* playback, bool paused,
                        const MapMarkers& arena_markers, const glm::vec3& listener,
                        const EffectAudio& sounds) {
    const auto play_horde = [&](std::vector<ZombieSound> events, std::uint16_t round, bool cleared,
                                const ZombieEconomy& economy) {
        if (const auto* stinger = zombie_ambience.update(
                round, cleared, economy, arena_markers.windows, events, arena_markers.traps))
            sounds.play(stinger, 0.42f);
        nearest_zombie_sounds(events, listener);
        for (const auto& event : events)
            sounds.play_at(event.file, event.position, event.volume, event.pitch,
                           eng::SoundKind::Zombie, event.range);
    };
    if (net && net->match_mode() == MatchMode::Zombies) {
        if (!paused && !net->paused())
            play_horde(net->zombie_tracks().take_sounds(), net->survival().wave,
                       net->survival().break_ticks != 0, net->economy());
    } else if (playback && playback->replay.mode == MatchMode::Zombies) {
        if (!paused) {
            const auto& recorded = playback->cursor.game();
            play_horde(replay_zombie_audio.sample(recorded.zombies(), recorded.current_tick()),
                       recorded.zombie_round(), recorded.zombies_left() == 0, recorded.economy());
        }
    } else {
        zombie_ambience = {};
    }
}

void EffectAudio::play(const char* name, float volume, float pitch) const {
    if (mixer)
        mixer->play(folder / name, volume * settings.effects_volume, pitch);
}

void EffectAudio::play_at(const char* name, const glm::vec3& position, float volume, float pitch,
                          eng::SoundKind kind, float range) const {
    if (mixer)
        mixer->play_at(folder / name, position, volume * settings.effects_volume, pitch, kind,
                       range);
}

void EffectAudio::gunshot(const char* name, bool suppressed, const glm::vec3* source) const {
    if (!mixer)
        return;
    const float gain = 0.9f * settings.effects_volume;
    if (source)
        mixer->play_at(folder / name, *source, gain, 1.0f, eng::SoundKind::Gunfire,
                       suppressed ? kSuppressedRange : 60.0f, suppressed);
    else
        mixer->play(folder / name, gain, 1.0f, suppressed);
}

namespace {

struct Clip {
    const char* file = nullptr;
    std::string_view caption;
};

// Kenney's Fighter pack has no flag, bomb, point, hill or one-minute lines.
// Keep those silent. Music and the existing objective HUD are independent.
constexpr Clip recording(Announcement cue) {
    using enum Announcement;
    switch (cue) {
        case MatchStart:
            return {"begin.wav", "Begin!"};
        case RoundStart:
            return {"fight.wav", "Fight!"};
        case RoundWon:
            return {"winner.wav", "Winner!"};
        case RoundLost:
            return {"you_lose.wav", "You lose!"};
        case Victory:
            return {"you_win.wav", "You win!"};
        case Defeat:
            return {"game_over.wav", "Game over!"};
        case Draw:
            return {"tie.wav", "Tie!"};
        default:
            return {};
    }
}

}  // namespace

MatchAudio::MatchAudio(const std::filesystem::path& assets) : folder_(assets / "score") {
    for (std::size_t i = 0; i < static_cast<std::size_t>(Announcement::Count); ++i) {
        const auto cue = static_cast<Announcement>(i);
        announcements_.set_voice_available(cue, recording(cue).file != nullptr);
    }
}

void MatchAudio::observe(const NetClient& client) {
    if (!client.has_match_state() || client.state() != NetClient::State::InGame)
        return;
    mode_ = client.match_mode();
    announcements_.observe(mode_, client.match_phase(), client.match_seconds(), client.round(),
                           client.my_team(), client.spectator() ? kNoPlayer : client.my_id(),
                           client.summary() ? &*client.summary() : nullptr);
}

void MatchAudio::leave(eng::AudioEngine* mixer) {
    announcements_.reset();
    caption_time_ = 0.0f;
    if (mixer) {
        mixer->stop(line_);
        mixer->stop(sting_, 0.2f);
    }
    line_ = sting_ = {};
}

void MatchAudio::update(eng::AudioEngine* mixer, const Settings& settings, bool lobby, float dt) {
    retry_ = std::max(0.0f, retry_ - dt);
    caption_time_ = std::max(0.0f, caption_time_ - dt);
    announcements_.advance(dt);
    const bool ready = mixer && mixer->ready();
    if (mixer) {
        mixer->set_music_volume(settings.music_volume);
        mixer->set_announcer_volume(settings.announcer_volume);
        if (loop_ && (!lobby || settings.music_volume == 0.0f)) {
            mixer->stop(loop_, 0.35f);
            loop_ = {};
        }
        if (lobby && ready && settings.music_volume > 0.0f && !mixer->playing(loop_) &&
            retry_ == 0.0f) {
            loop_ = mixer->play_music(folder_ / "menu.wav", true, 0.45f);
            if (!loop_)
                retry_ = 5.0f;
        }
    }
    // Captions remain available with a muted or suspended device.
    if (lobby || (ready && mixer->playing(line_)))
        return;
    const auto cue = announcements_.next();
    if (!cue)
        return;
    const auto info = announcement_info(*cue);
    const auto clip = recording(*cue);
    if (clip.file) {
        caption_ = clip.caption;
        caption_time_ = 1.85f;
        line_ = ready && settings.announcer_volume > 0.0f ? mixer->announce(folder_ / clip.file)
                                                          : eng::SoundHandle{};
    }
    if (info.music != MusicCue::None && ready && settings.music_volume > 0.0f) {
        mixer->stop(sting_, 0.08f);
        sting_ = mixer->play_music(folder_ / (std::string{info.key} + ".wav"));
    }
    eng::log::info("Match audio: mode={} cue={} caption={} voice={} music={}",
                   match_mode_name(mode_), info.key, clip.file ? clip.caption : "none",
                   clip.file && static_cast<bool>(line_),
                   info.music != MusicCue::None && static_cast<bool>(sting_));
}

void MatchAudio::draw_caption(bool shopping) const {
    if (caption_time_ <= 0.0f || caption_.empty())
        return;
    const auto screen = ImGui::GetIO().DisplaySize;
    auto* layer = ImGui::GetForegroundDrawList();
    const auto* begin = caption_.data();
    const auto* end = begin + caption_.size();
    const auto text = ImGui::CalcTextSize(begin, end);
    const float scale = ui::scale();
    const float x = (screen.x - text.x) * 0.5f;
    const float pad = 6.0f * scale;
    float y = screen.y * 0.72f - text.y * 0.5f;
    if (shopping) {
        const float bottom =
            screen.y * 0.5f + ShopControls::kHalfHeight * ShopControls::scale(screen.x, screen.y);
        y = std::min(screen.y - text.y - pad, bottom + 2.0f * pad);
    }
    layer->AddRectFilled({x - 2 * pad, y - pad}, {x + text.x + 2 * pad, y + text.y + pad},
                         IM_COL32(8, 16, 25, 220), 4.0f * scale);
    layer->AddText({x, y}, ui::accent, begin, end);
}

}  // namespace game
