#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "engine/net/transport.h"
#include "game/server/map_library.h"
#include "game/server/moderation.h"
#include "game/server/report_store.h"
#include "game/server/server_game.h"
#include "game/server/spectator_stream.h"
#include "game/server/stats_store.h"
#include "game/server/vote_kick.h"
#include "game/shared/bot.h"
#include "game/shared/protocol.h"
#include "game/shared/replay.h"
#include "game/shared/weapon.h"

namespace game {

// The dedicated server polls the real transport once. A peer belongs to
// exactly one game from its first valid hello until it disconnects.
class ReplayArchive;
class RoomRouter {
public:
    RoomRouter(std::vector<MapGeometry> rotation, Arsenal arsenal, std::size_t max_rooms = 4,
               int bots = 0, BotConfig config = {}, StatsStore* stats = nullptr,
               std::optional<std::filesystem::path> record = std::nullopt,
               std::function<void(const Replay&)> replay_sink = {});

    void enable_archive(ReplayArchive& archive);
    void flush_reports();
    void enable_reviews(ReplayArchive& archive);
    void flush_reviews();
    void enable_balance(ServerGame::BalanceSink sink);
    void flush_balance();
    void enable_moderation(const std::filesystem::path& bans, const std::filesystem::path& words);
    bool admin(std::string_view line, eng::IServerTransport& net);
    // Stop accepting players immediately and let each active map finish.
    // main also enforces this limit in real time if ticks fall behind.
    static constexpr int kDrainSeconds = 600;
    void begin_drain(eng::IServerTransport& net);
    void force_drain(eng::IServerTransport& net);
    bool draining() const { return drain_ticks_.has_value(); }
    bool drained() const;

    void handle_event(const eng::NetEvent& event, eng::IServerTransport& net);
    void tick(eng::IServerTransport& net);
    std::string status_json() const;
    std::size_t player_count() const;

    // The permanent public room owns --record and supplies the process tick.
    ServerGame& first() { return *rooms_.front().game; }

private:
    struct Room {
        std::unique_ptr<ServerGame> game;
        // Only human players enter RoomTransport or the kick vote roster.
        std::set<std::uint32_t> peers;
        std::map<std::uint32_t, std::string> names;
        std::set<std::uint32_t> spectators;
        std::map<std::uint32_t, std::string> spectator_names;
        SpectatorStream stream;
        std::map<std::uint32_t, std::string> profiles;
        std::string owner_profile;
        std::map<std::uint32_t, std::uint32_t> last_command;
        std::set<std::uint32_t> muted;
        VoteKick vote;
        std::map<std::uint32_t, std::deque<std::string>> recent_chat;
        // A replay sink outlives vector reallocations and room erases.
        std::shared_ptr<std::string> archived_replay;
        std::string pending_replay;
        std::size_t number = 0;  // stable in logs, never the invite code
        std::uint32_t empty_ticks = 0;
        bool closed = false;  // Keep the game for final recording and log flushes.
        std::string code;     // empty for a public match
        std::optional<std::uint32_t> owner;
        RoomSettingsMsg settings;
        CompetitionStateMsg competition;
        bool series_started = false;
        std::map<std::uint32_t, std::uint32_t> last_ready;
        // Social party state follows connections across map changes. Its
        // readiness is independent of competitive warmup and map vetoes.
        std::map<std::uint32_t, bool> party;
        bool party_lobby = false;
        std::uint32_t lobby_guest_ticks = 0;
        std::map<std::uint32_t, std::uint64_t> next_party_join;
        std::map<std::uint32_t, std::uint64_t> next_party_ready;
        std::optional<std::uint32_t> changed_at;
        MapTransfer upload;
        std::uint64_t upload_window = 0;
        std::uint64_t upload_expires = 0;
        std::size_t chunks_received = 0;
        // The library can change while this game uses an immutable copy.
        bool from_library = false;
        bool retired = false;
        std::map<std::uint32_t, LibraryRequestMsg> library_views;
        std::map<std::uint32_t, std::string> eligible_votes;
        std::optional<std::uint32_t> validated_at;
        std::string custom_json;  // Only the active map, including for late joiners.

        void send_map(std::uint32_t peer, eng::IServerTransport& net) const;
        void send_info(std::uint32_t peer, eng::IServerTransport& net) const;
        void send_party(std::uint32_t peer, eng::IServerTransport& net, bool leave = false) const;
        void release_lobby();
        void publish_party(eng::IServerTransport& net, bool reset_ready = false);
        void send_competition(std::uint32_t peer, eng::IServerTransport& net) const;
        void publish_competition(eng::IServerTransport& net, bool include_settings = false);
        void drop_competitor(std::uint32_t peer, eng::IServerTransport& net);
        void update_competition(MatchPhase before, eng::IServerTransport& net);
        void leave_spectator(std::uint32_t peer);
        void close_spectators(RejectReason reason, eng::IServerTransport& net);
    };

    static void warn_update(const Room& room, eng::IServerTransport& net);
    void close_for_update(Room& room, eng::IServerTransport& net);
    static std::int64_t wall_seconds();
    static void announce(const std::set<std::uint32_t>& audience, eng::IServerTransport& net,
                         std::string_view text,
                         std::optional<std::uint32_t> recipient = std::nullopt);
    void bind_review(Room& room);
    void bind_archive(Room& room);
    void finish_reports(Room& room);
    static void notice(std::uint32_t peer, ModerationKind kind, eng::IServerTransport& net,
                       ReportReason reason = ReportReason::Other);
    void grant_admins(const Room& room, eng::IServerTransport& net) const;
    void remove_peer(Room& room, std::uint32_t peer, ModerationKind kind, ReportReason reason,
                     eng::IServerTransport& net);
    bool moderate(const AdminCommand& command, ReportReason reason, eng::IServerTransport& net);
    void handle_report(Room& room, std::uint32_t peer, const ReportPlayerMsg& msg,
                       eng::IServerTransport& net);
    void handle_admin(Room& room, std::uint32_t peer, const AdminRequestMsg& msg,
                      eng::IServerTransport& net);
    AdminPageMsg admin_page(RemoteAction page, std::uint32_t index) const;
    bool apply_admin(const AdminRequestMsg& msg, eng::IServerTransport& net);
    void handle_library(Room& room, std::uint32_t peer, const LibraryRequestMsg& msg,
                        eng::IServerTransport& net);
    LibraryStatus update_library(Room& room, std::uint32_t peer, const LibraryRequestMsg& msg,
                                 eng::IServerTransport& net);
    void refresh_featured(eng::IServerTransport* net = nullptr);
    void refresh_library(eng::IServerTransport& net);
    void finish_shared_match(Room& room);
    void retire_map(Room& room, eng::IServerTransport& net);
    bool handle_chat(Room& room, const eng::NetEvent& event, eng::IServerTransport& net);
    bool change_map(const AdminCommand& command, eng::IServerTransport& net);
    Room& open_public(const std::optional<std::filesystem::path>& record);
    Room* select_room(const ClientHello& hello, std::uint32_t peer);
    void party_action(Room& room, std::uint32_t peer, PartyAction action,
                      eng::IServerTransport& net);
    bool configure(Room& room, const RoomSettingsMsg& settings, eng::IServerTransport& net,
                   bool rematch = false);
    bool replace_game(Room& room, const RoomSettingsMsg& settings, eng::IServerTransport& net,
                      bool continue_series = false);
    CompetitionStateMsg competition_for(const RoomSettingsMsg& settings) const;
    void competition_action(Room& room, std::uint32_t peer, const CompetitionActionMsg& action,
                            eng::IServerTransport& net);
    void prepare_competition(Room& room, eng::IServerTransport& net);
    void select_series_map(Room& room, Team team, std::uint8_t map, eng::IServerTransport& net);
    void load_series_map(Room& room, eng::IServerTransport& net);

    std::vector<MapGeometry> rotation_;
    Arsenal arsenal_;
    std::size_t max_rooms_;
    int bots_;
    BotConfig config_;
    StatsStore* stats_;
    std::function<void(const Replay&)> replay_sink_;
    ServerGame::BalanceSink balance_sink_;
    ReplayArchive* review_archive_ = nullptr;
    std::size_t next_number_ = 1;
    std::vector<Room> rooms_;
    std::optional<std::uint32_t> drain_ticks_;
    std::set<std::uint32_t> awaiting_hello_;
    BanStore bans_;
    ReportStore reports_;
    MapLibrary library_;
    std::vector<MapGeometry> featured_;
    ReplayArchive* archive_ = nullptr;
    // Room ticks may freeze or reset. This router clock advances independently.
    std::uint64_t moderation_tick_ = 0;
    using Cooldowns = std::map<std::string, std::uint64_t>;
    Cooldowns report_limits_, page_limits_, action_limits_;
    Cooldowns browse_limits_, download_limits_, publish_limits_, vote_limits_;
    std::map<std::uint32_t, std::uint64_t> feedback_limits_;
    std::set<std::uint32_t> removing_;
    bool allowed(Cooldowns& limits, const std::string& key, std::uint64_t ticks);
    void reject_action(std::uint32_t peer, ModerationKind kind, eng::IServerTransport& net);
    WordFilter filter_;
};

}  // namespace game
