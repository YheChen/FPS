#pragma once

#include "game/client/update_retry.h"

#include <array>
#include <cstddef>
#include <filesystem>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "engine/platform/input.h"
#include "engine/rendering/texture.h"
#include "game/client/challenge_ui.h"
#include "game/client/class_screen.h"
#include "game/client/cosmetic_ui.h"
#include "game/client/library_ui.h"
#include "game/client/moderation_ui.h"
#include "game/client/profile_ui.h"
#include "game/client/settings.h"
#include "game/client/theater.h"
#include "game/shared/protocol.h"

namespace game {

class NetClient;
class WeaponPreview;
struct Arsenal;

enum class MenuContext { Lobby, Connecting, Practice, Match, Replay, Bots, TutorialComplete };
enum class SettingsTab { General, Display, Graphics, Gamepad, Map, Hud, Audio, Profile };

struct HudEditor {
    std::size_t page = 0;
    std::size_t element = 0;
};
enum class MenuAction {
    None,
    Join,
    JoinRoom,
    CreateRoom,
    ApplySettings,
    UploadMap,
    Library,
    Publish,
    LibraryBots,
    Edit,
    TestMap,
    Practice,
    Surf,
    FiringRange,
    Tutorial,
    TutorialBots,
    Replay,
    Resume,
    Leave,
    Quit,
    Reload,
    CancelRetry,
    Bots
};

struct MenuStatus {
    MenuContext context;
    std::string_view message;
    int attempts = 0;
    float retry_seconds = 0;
    bool touch = false;
    MatchPhase phase = MatchPhase::Playing;
    bool testing = false;
    NetClient* net = nullptr;
    const Arsenal* arsenal = nullptr;
    WeaponPreview* preview = nullptr;
    RetryKind retry = RetryKind::None;
    double retry_remaining = 0;
};

class Menu {
public:
    Menu(const std::filesystem::path& assets, const Settings& preferences);
    void open_party() { page_ = Page::Party; }
    bool showing_party() const { return page_ == Page::Party; }

    MenuAction draw(const MenuStatus& status, Settings& settings, std::span<char> name,
                    std::span<char> address, const eng::InputState& input);
    void reset() {
        if (page_ == Page::Recent)
            theater.cancel();
        party_exit_ = false;
        page_ = Page::Play;
        profile_ = {};
        capture_.reset();
        pad_capture_.reset();
    }
    void open_library(NetClient& net, const BoxMap* publish = nullptr, bool new_room = false) {
        library_.open(net, publish, new_room);
        page_ = Page::Library;
    }
    const RoomSettingsMsg& library_setup() const { return library_.setup(); }
    void open_players() {
        players_ = {};
        page_ = Page::Players;
    }
    bool capturing() const { return capture_.has_value() || pad_capture_.has_value(); }
    bool back();  // true if a subpage consumed Escape
    const char* page_name(bool paused) const;
    void select_surf(std::string_view path) { surf_map_ = path; }
    const std::string& surf_map() const { return surf_map_; }
    const RoomSettingsMsg& bots() const { return bots_; }
    const char* room_code() const { return code_.data(); }
    void update_room(const RoomInfoMsg& info, std::string invite);
    void leave_room();
    void upload_result(bool sent, const std::string& path) {
        feedback_ = sent ? Feedback::Pending : Feedback::Invalid;
        if (sent)
            draft_.map = path;
    }
    const RoomSettingsMsg& room_settings() const { return draft_; }
    Theater theater;

private:
    enum class Page {
        Play,
        Challenges,
        Settings,
        Controls,
        Classes,
        Cosmetics,
        Players,
        Library,
        Confirm,
        Bots,
        Surf,
        JoinRoom,
        History,
        Preview,
        Party,
        Recent,
        TutorialOffer,
        TutorialComplete
    };
    enum class Feedback { Ready, Pending, Applied, Rejected, Invalid };
    enum class RoomTab { Setup, Rules, House, Team };
    Page page_ = Page::Play;
    std::string surf_map_;
    RoomSettingsMsg bots_{"", MatchMode::Tdm, 5};
    // Allow an extra character so pasting an overlong code fails validation.
    std::array<char, kRoomCodeLength + 2> code_{};
    RoomInfoMsg room_;
    bool party_exit_ = false;
    RoomTab room_tab_ = RoomTab::Setup;
    std::size_t bots_tab_ = 0;
    std::size_t house_tab_ = 0;
    std::size_t veto_choice_ = 0;
    RoomSettingsMsg draft_;
    std::string invite_;
    double copied_until_ = 0.0;
    Feedback feedback_ = Feedback::Ready;
    std::vector<std::string> maps_;
    ProfileEditor profile_;
    ChallengeScreen challenges_;
    CosmeticScreen cosmetics_;
    ModerationScreen players_;
    LibraryScreen library_;
    std::optional<RankTier> last_tier_;  // Lobby display only, forgotten on profile switch.
    SettingsTab preferences_ = SettingsTab::General;
    HudEditor hud_editor_;
    ClassScreen classes_;
    int controls_ = 0;
    std::optional<Action> capture_;
    std::optional<PadAction> pad_capture_;
    std::optional<eng::Texture2D> art_;
};

}  // namespace game
