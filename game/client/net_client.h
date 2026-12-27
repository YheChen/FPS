#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include <glm/glm.hpp>
#include <memory>

#include "engine/net/client_transport.h"
#include "game/client/challenge_feed.h"
#include "game/client/library_state.h"
#include "game/client/moderation_state.h"
#include "game/client/results.h"
#include "game/client/rocket_view.h"
#include "game/client/snapshot_loss.h"
#include "game/client/voice_chat.h"
#include "game/client/zombie_tracks.h"
#include "game/shared/cosmetics.h"
#include "game/shared/grenade.h"
#include "game/shared/input_command.h"
#include "game/shared/interpolation.h"
#include "game/shared/player_movement.h"
#include "game/shared/profile.h"
#include "game/shared/protocol.h"
#include "game/shared/snapshot_history.h"

// Client-side connection state machine (networking stage 2: remote players
// carry snapshot-interpolation history; the local player's authoritative
// acks are surfaced for prediction reconciliation).
namespace game {

struct BoxMap;

// The fire, blast and death messages share one reliable channel. Capture the
// source before the next blast in an airstrike overwrites the previous one.
struct DeathImpact {
    KillSource source = KillSource::Weapon;
    glm::vec3 ray{0.0f};
    std::optional<glm::vec3> origin;
};

// A wave enemy leaves immediately after dying. Capture the feed labels
// before a PlayerLeft or the next raider can reuse its slot in this poll.
struct DeathEvent {
    PlayerDiedMsg message;
    std::string killer;
    std::string victim;
    std::uint8_t killer_emblem = 0;
    std::uint8_t victim_emblem = 0;
};

struct NameCard {
    std::uint8_t level = 0;
    RankTier tier = RankTier::Unranked;
    std::uint8_t badge = 0;
    std::uint8_t emblem = 0;
};

struct NetPlayer {
    glm::vec3 last_hit_ray{0.0f};
    std::optional<DeathImpact> death_impact;
    std::string name;
    bool bot = false;
    std::uint32_t peer = 0;
    std::optional<std::uint32_t> xp;
    std::uint16_t best_wave = 0;
    std::uint16_t best_round = 0;
    RankTier tier = RankTier::Unranked;
    std::uint8_t badge = 0;
    Cosmetics equipped{};
    std::uint16_t owned = 0;
    std::uint8_t level() const { return xp ? profile_level(*xp) : 0; }
    NameCard name_card() const { return {level(), tier, badge, equipped.emblem}; }
    glm::vec3 position{0.0f};  // newest raw snapshot state
    glm::vec3 velocity{0.0f};
    float yaw = 0.0f;
    float pitch = 0.0f;
    bool on_ground = false;
    bool crouching = false;
    bool light_step = false;
    std::uint8_t weapon_slot = 0;
    Attachments parts{};
    bool seen_in_snapshot = false;
    bool new_track = false;  // interpolation restarted during the latest poll
    bool alive = false;
    std::uint8_t health = 100;
    std::uint8_t armor = 0;
    // Taken from the snapshot flag rather than only from PlayerJoined, so a
    // client that missed a join -- or whose teams were rebalanced between
    // matches -- is never shooting at the wrong colour.
    Team team = Team::A;
    SnapshotBuffer history;  // for interpolation (remote players)
};

// Authoritative state for the LOCAL player from the newest snapshot; input
// to Prediction::reconcile.
struct SelfAck {
    PlayerState state;
    std::uint32_t last_processed_input = 0;
    std::uint32_t server_tick = 0;
    float yaw = 0.0f;
};

class NetClient {
public:
    enum class State : std::uint8_t {
        Connecting,       // transport handshake in flight
        AwaitingWelcome,  // hello sent
        InGame,
        Rejected,
        Disconnected,
    };

    static std::optional<NetClient> connect(const std::string& host, std::uint16_t port,
                                            ClientHello hello);

    static NetClient attach(std::unique_ptr<eng::IClientTransport> transport, ClientHello hello);

    // Pumps the network; updates players from the newest snapshot.
    void poll();

    // Sends the newest command plus up to 2 previous ones (loss redundancy).
    // `view_tick` is the interpolation render tick (for server-side rewind).
    void send_input(const std::deque<InputCommand>& recent_newest_first, std::uint32_t client_tick,
                    std::uint32_t view_tick);

    State state() const { return state_; }
    const char* state_name() const;
    // The notice can arrive in the same poll as a rejection or disconnect.
    bool lost_connection() const { return lost_connection_; }
    bool updating() const { return updating_; }
    // Only meaningful in State::Rejected.
    RejectReason reject_reason() const { return reject_reason_; }
    std::string rejection_message() const;
    std::optional<RoomInfoMsg> take_room_info() {
        return std::exchange(pending_room_info_, std::nullopt);
    }
    bool take_room_reset() { return std::exchange(room_reset_, false); }
    void apply_room_settings(const RoomSettingsMsg& settings);
    const HouseRules& rules() const { return rules_; }
    const RoomSettingsMsg& room_settings() const { return room_settings_; }
    bool room_owner() const { return room_owner_; }
    const PartyStateMsg& party() const { return party_; }
    void party_action(PartyAction action);
    bool in_party() const { return my_party_member() != nullptr; }
    bool party_ready() const {
        const auto* member = my_party_member();
        return member && member->ready;
    }
    bool take_party_return() { return std::exchange(party_return_, false); }
    const CompetitionStateMsg& competition() const { return competition_; }
    void competition_action(CompetitionAction action, std::uint8_t map = 0);
    bool paused() const { return competition_.pause_ticks != 0; }
    // Latch both edges, even if a short pause and resume arrive in one poll.
    bool take_pause_reset() { return std::exchange(pause_reset_, false); }
    // The map identifier is derived from the upload, never from settings.map.
    const LibraryState& library() const { return library_; }
    bool request_library(const LibraryRequestMsg& request);
    bool publish_map(const BoxMap& map);
    bool upload_map(const BoxMap& map, const RoomSettingsMsg& settings);
    std::shared_ptr<const BoxMap> custom_map(std::string_view path) const {
        return path == server_map_ ? custom_map_ : nullptr;
    }
    void choose_class(PlayerClass choice);
    const ModerationState& moderation() const { return moderation_; }
    bool report_player(std::uint8_t id, ReportReason reason);
    bool request_admin(const AdminRequestMsg& request);
    bool equip_cosmetics(Cosmetics choice);
    Cosmetics cosmetics(std::uint8_t id) const {
        const auto it = players_.find(id);
        return it == players_.end() ? Cosmetics{} : it->second.equipped;
    }
    void send_spray();
    std::vector<SprayPlacedMsg> take_sprays() { return std::exchange(sprays_, {}); }

    bool spectator() const { return hello_.spectator; }
    bool has_snapshot() const { return !snapshots_.frames().empty(); }
    std::uint32_t open_doors() const { return open_doors_; }
    std::optional<std::uint64_t> broken() const { return broken_; }
    std::uint8_t my_id() const { return my_id_; }
    std::uint32_t server_tick() const { return latest_server_tick_; }
    // The map the server says it is running, from ServerWelcome. Empty until
    // the welcome arrives. The client loads its map before connecting, so
    // this is what it has to be checked against -- playing a match against
    // geometry the server is not simulating is silently, unfixably wrong.
    void set_door_count(std::size_t count) { door_count_ = count; }
    const std::string& server_map() const { return server_map_; }
    std::uint32_t last_processed_input() const { return last_processed_input_; }
    std::optional<unsigned> snapshot_loss() const { return snapshot_loss_.percent(); }
    std::uint32_t rtt_ms() const { return transport_->rtt_ms(); }
    const eng::NetStats& stats() const { return transport_->stats(); }
    void set_simulation(const eng::NetSimConfig& config) { transport_->set_simulation(config); }

    // All players by id, including the local one.
    const std::map<std::uint8_t, NetPlayer>& players() const { return players_; }
    std::string player_name(std::uint8_t id) const {
        const auto it = players_.find(id);
        return it != players_.end() ? it->second.name : "world";
    }

    // Consumes the newest authoritative self state (nullopt if none arrived
    // since the last call).
    std::optional<SelfAck> take_self_ack();
    // The newest WeaponStatus since the last call, as an EDGE: the server
    // sends one only when something changed, and the predicted loadout (M57)
    // reconciles against each one exactly once rather than re-snapping to a
    // stale level every tick. The level accessors below stay for what is not
    // predicted: the grenade count and the pin.
    std::optional<WeaponStatusMsg> take_weapon_status();
    // True once after a welcome and once after each own respawn: the two
    // moments the server calls reset_loadout on its copy, so the predicted
    // loadout (M57) resets in step. Consumed at the top of the frame, BEFORE
    // the tick loop -- self_alive() flips inside poll(), and a reset that
    // waited for the post-loop event drain would let the first ticks of a new
    // life predict shots on the dead life's magazine.
    bool take_loadout_reset();

    // --- combat state (server-authoritative) ---------------------------
    struct Scores {
        std::uint16_t kills = 0;
        std::uint16_t deaths = 0;
    };
    const std::map<std::uint8_t, Scores>& scores() const { return scores_; }
    std::uint8_t chamber_lives(std::uint8_t id) const;
    std::uint16_t chamber_contenders() const;

    // Includes legacy records. Names are display labels and may repeat.
    const LeaderboardMsg& leaderboard() const { return leaderboard_; }
    bool level_up() const { return level_up_; }
    const ResultsProgress& results() const { return results_; }
    ResultsProgress& results() { return results_; }
    ChallengeFeed& challenges() { return challenges_; }
    NameCard summary_card(std::uint8_t id) const { return summary_cards_[id]; }
    float self_health() const { return self_health_; }
    std::uint8_t self_armor() const { return self_armor_; }
    // A snapshot can arrive before the matching map change. Never pair a
    // partial set of timers with the current arena's marker indices.
    bool has_pickup_state(std::size_t count) const {
        return state_ == State::InGame && match_phase_ == MatchPhase::Playing &&
               !round_mode(match_mode_) && !party_mode(match_mode_) &&
               match_mode_ != MatchMode::Zombies && objectives_.mode == match_mode_ &&
               pickup_ticks_.size() == count;
    }
    const std::vector<std::uint16_t>& pickup_ticks() const { return pickup_ticks_; }
    std::uint8_t streak() const { return streak_; }
    std::uint8_t rewards() const { return rewards_; }
    std::uint16_t uav_ticks() const { return uav_ticks_; }
    const std::vector<StrikeView>& strikes() const { return strikes_; }
    const std::vector<SentryView>& sentries() const { return sentries_; }
    std::uint8_t self_ammo() const { return self_ammo_; }
    bool self_reloading() const { return self_reloading_; }
    std::uint8_t self_weapon_slot() const { return self_slot_; }
    std::uint8_t self_magazine() const { return self_magazine_; }
    bool self_switching() const { return self_switching_; }
    bool self_alive() const { return !spectator() && self_alive_; }

    // The killer's view over the couple of seconds before the local player
    // died, oldest first. Empty when there is nothing to show -- an
    // environment death, or a killer who had only just spawned. Cleared on
    // respawn so a later death cannot replay an older one.
    const std::vector<ViewSample>& kill_cam() const { return kill_cam_; }
    std::uint8_t kill_cam_killer() const { return kill_cam_killer_; }
    // Freeze identity and health on receipt. A slot may change hands before respawn.
    const std::optional<DeathRecapMsg>& death_recap() const { return death_recap_; }
    const std::string& recap_name() const { return recap_name_; }
    MatchMode match_mode() const { return match_mode_; }
    const RoundView& round() const { return round_; }
    const SurvivalView& survival() const { return survival_; }
    const ZombieEconomy& economy() const { return economy_; }
    std::uint8_t repair_ticks(std::size_t window_index) const {
        return survival_.repair_window == window_index ? survival_.repair_ticks : 0;
    }
    const ZombieBossView& zombie_boss() const { return zombie_boss_; }
    const std::vector<AcidView>& acid() const { return acid_; }
    std::uint16_t money() const { return money_; }
    std::uint8_t owned() const { return owned_; }
    bool owns_slot(std::uint8_t slot) const { return owns_weapon(owned_, slot); }
    const PlayerClass& active_class() const { return active_class_; }
    Perk perk() const { return perk_; }
    bool quickdraw() const { return quickdraw_; }
    std::uint8_t zombie_perks() const { return zombie_perks_; }
    std::uint8_t upgrades() const { return upgrades_; }
    bool infected() const { return match_mode_ == MatchMode::Infected && my_team_ == Team::B; }
    bool fixed_loadout() const {
        return match_mode_ == MatchMode::GunGame || match_mode_ == MatchMode::Oitc ||
               match_mode_ == MatchMode::Duel || infected();
    }
    bool uses_team_camera() const { return round_mode(match_mode_) || coop_mode(match_mode_); }
    bool downed(std::uint8_t id) const {
        return coop_mode(match_mode_) && id < kMaxPlayers &&
               (survival_.down_mask & (1u << id)) != 0;
    }
    // Zombies (M126): the horde near us, tracked per serial for drawing.
    ZombieTracks& zombie_tracks() { return zombie_tracks_; }
    const ZombieTracks& zombie_tracks() const { return zombie_tracks_; }
    bool boss(std::uint8_t id) const {
        return match_mode_ == MatchMode::Survival && id < kMaxPlayers &&
               (survival_.boss_mask & (1u << id)) != 0;
    }
    bool buy_phase() const {
        // Survival sends the break countdown in MatchState and zero in
        // combat. A late snapshot must not reopen the shop in a new wave.
        return !paused() && match_phase_ == MatchPhase::Playing &&
               ((match_mode_ == MatchMode::Search && round_.phase == RoundPhase::Buy) ||
                (match_mode_ == MatchMode::Survival && match_seconds_ != 0));
    }
    bool round_result() const {
        return match_phase_ == MatchPhase::Playing && round_mode(match_mode_) &&
               round_.phase == RoundPhase::Result;
    }
    // The duel's countdown before each round: frozen like a buy phase, no shop.
    bool round_freeze() const {
        return match_phase_ == MatchPhase::Playing && match_mode_ == MatchMode::Duel &&
               round_.phase == RoundPhase::Buy;
    }
    bool combat_frozen() const {
        return paused() || buy_phase() || round_result() || round_freeze();
    }
    const ObjectiveState& objectives() const { return objectives_; }
    std::vector<ObjectiveEventMsg> take_objective_events() {
        return std::exchange(objective_events_, {});
    }
    bool has_match_state() const { return has_match_state_; }
    MatchPhase match_phase() const { return match_phase_; }
    std::uint16_t match_seconds() const { return match_seconds_; }
    const std::optional<MatchSummaryMsg>& summary() const { return summary_; }
    std::optional<HighlightMsg> take_highlight() { return std::exchange(highlight_, std::nullopt); }
    const std::vector<VoteChoice>& vote_choices() const { return vote_choices_; }
    void cast_vote(std::uint8_t index);

    VoiceChat& voice() { return *voice_; }
    bool muted(std::uint8_t id) const { return voice_->muted(id); }
    bool talking(std::uint8_t id) const { return voice_->talking(id); }
    void send_voice(const VoiceFrameMsg& frame);
    void toggle_mute(std::uint8_t id);
    void send_ping(Callout callout);
    std::vector<PingMsg> take_pings() { return std::exchange(pings_, {}); }

    // Team scores come off the wire rather than being summed from scores():
    // a team keeps the kills of players who have since disconnected, and the
    // client only knows about the ones still here.
    std::uint16_t team_score(Team team) const {
        return team == Team::A ? team_score_a_ : team_score_b_;
    }
    Team my_team() const { return my_team_; }
    // Grenades (M55). Live positions for rendering, and what is in your hand.
    const std::vector<GrenadeStateMsg::Live>& grenades() const { return grenades_; }
    std::vector<GrenadeExplodedMsg> take_grenade_blasts() {
        return std::exchange(grenade_blasts_, {});
    }
    const RocketViews& rockets() const { return rockets_; }
    std::vector<RocketExplodedMsg> take_rocket_blasts() {
        return std::exchange(rocket_blasts_, {});
    }
    std::uint8_t self_grenades() const { return self_grenades_; }
    GrenadeKind self_tactical() const { return self_tactical_; }
    const std::vector<SmokeCloud>& smoke_clouds() const { return smoke_clouds_; }
    void advance_effects(float dt);
    float flash_strength() const;
    bool self_cooking() const { return self_cooking_; }
    // Nobody's team but your own is known before their first snapshot, so this
    // answers "is that one of mine" for a specific id.
    bool same_team(std::uint8_t id) const {
        const auto it = players_.find(id);
        return !free_for_all(match_mode_) && it != players_.end() && it->second.team == my_team_;
    }

    // One line of chat as the client will show it. The NAME is resolved at
    // receipt rather than stored as an id: a player who leaves mid-match
    // should not turn their earlier messages into "unknown".
    struct ChatLine {
        std::uint8_t sender = kNoPlayer;
        std::string name;
        std::string text;
    };
    // Sends what the local player typed. Sanitized here too, so the local
    // echo cannot show something the server would have stripped -- but the
    // server's copy is the one that decides what everyone else sees.
    void send_chat(std::string_view text);
    // The map the server has rotated to, once. Returns a value exactly once
    // per change; the caller rebuilds the world and everything in it.
    std::optional<std::string> take_map_change();
    std::vector<ChatLine> take_chat_lines();

    // Drained event queues (visuals/audio are the caller's job).
    std::vector<FireEventMsg> take_fire_events();
    std::vector<HitConfirmMsg> take_hit_confirms() { return std::exchange(hit_confirms_, {}); }
    std::vector<PlayerDamagedMsg> take_damage_events();
    std::vector<DeathEvent> take_death_events();
    std::vector<PlayerRespawnedMsg> take_respawn_events();

private:
    explicit NetClient(std::unique_ptr<eng::IClientTransport> transport)
        : transport_(std::move(transport)) {}

    void send_map_chunks(std::string_view json);
    void send_library_request(const LibraryRequestMsg& request);
    bool install_map(std::string_view path);
    void handle_message(const std::vector<std::uint8_t>& data);
    void clear_death_view();
    const PartyMember* my_party_member() const;

    std::unique_ptr<eng::IClientTransport> transport_;
    std::unique_ptr<VoiceChat> voice_ = std::make_unique<VoiceChat>();
    std::deque<bool> resumed_mutes_;
    ClientHello hello_;
    std::optional<PlayerClass> pending_class_;
    std::optional<std::uint32_t> last_class_tick_;
    bool room_owner_ = false;
    HouseRules rules_{};
    RoomSettingsMsg room_settings_;
    PartyStateMsg party_;
    bool party_return_ = false;
    CompetitionStateMsg competition_;
    bool pause_reset_ = false;
    std::optional<RoomInfoMsg> pending_room_info_;
    bool room_reset_ = false;
    State state_ = State::Connecting;
    bool lost_connection_ = false;
    bool updating_ = false;
    RejectReason reject_reason_ = RejectReason::VersionMismatch;
    std::uint8_t my_id_ = 0;
    std::uint32_t latest_server_tick_ = 0;
    SnapshotLoss snapshot_loss_;
    SnapshotHistory snapshots_;
    std::uint32_t open_doors_ = 0;
    std::optional<std::uint64_t> broken_;
    std::size_t door_count_ = kMaxDoors;
    std::string server_map_;
    MapTransfer download_;
    LibraryState library_;
    std::shared_ptr<const BoxMap> custom_map_;
    LeaderboardMsg leaderboard_;
    ChallengeFeed challenges_;
    ModerationState moderation_;
    std::vector<ViewSample> kill_cam_;
    std::uint8_t kill_cam_killer_ = kNoPlayer;
    std::optional<DeathRecapMsg> death_recap_;
    std::string recap_name_;
    std::uint32_t last_processed_input_ = 0;
    std::map<std::uint8_t, NetPlayer> players_;
    std::optional<SelfAck> pending_self_ack_;

    std::map<std::uint8_t, Scores> scores_;
    float self_health_ = 100.0f;
    std::uint8_t self_armor_ = 0;
    std::vector<std::uint16_t> pickup_ticks_;
    std::uint8_t streak_ = 0;
    std::uint8_t rewards_ = 0;
    std::uint16_t uav_ticks_ = 0;
    std::vector<StrikeView> strikes_;
    std::vector<SentryView> sentries_;
    std::optional<WeaponStatusMsg> pending_weapon_status_;
    bool loadout_reset_pending_ = false;
    std::uint8_t self_ammo_ = 0;
    bool self_reloading_ = false;
    std::uint8_t self_slot_ = 0;
    std::uint8_t self_magazine_ = 0;
    bool self_switching_ = false;
    bool self_alive_ = true;
    bool life_known_ = false;
    MatchMode match_mode_ = MatchMode::Tdm;
    RoundView round_;
    SurvivalView survival_;
    ZombieEconomy economy_;
    ZombieBossView zombie_boss_;
    std::vector<AcidView> acid_;
    ZombieTracks zombie_tracks_;
    std::uint16_t money_ = 0;
    std::uint8_t owned_ = 0;
    PlayerClass active_class_{};
    Perk perk_ = Perk::Quickdraw;
    bool quickdraw_ = false;
    std::uint8_t zombie_perks_ = 0;
    std::uint8_t upgrades_ = 0;
    std::uint32_t weapon_sequence_ = 0;
    ObjectiveState objectives_;
    std::vector<ObjectiveEventMsg> objective_events_;
    bool has_match_state_ = false;
    MatchPhase match_phase_ = MatchPhase::Playing;
    std::optional<MatchSummaryMsg> summary_;
    std::array<NameCard, kMaxPlayers> summary_cards_{};
    bool level_up_ = false;
    ResultsProgress results_;
    std::optional<HighlightMsg> highlight_;
    std::vector<VoteChoice> vote_choices_;
    std::uint16_t match_seconds_ = 0;
    std::uint16_t team_score_a_ = 0;
    std::uint16_t team_score_b_ = 0;
    Team my_team_ = Team::A;
    std::vector<GrenadeStateMsg::Live> grenades_;
    std::vector<GrenadeExplodedMsg> grenade_blasts_;
    RocketViews rockets_;
    std::vector<RocketExplodedMsg> rocket_blasts_;
    std::optional<glm::vec3> last_blast_;
    std::uint8_t self_grenades_ = 0;
    GrenadeKind self_tactical_ = GrenadeKind::Frag;
    std::vector<SmokeCloud> smoke_clouds_;
    float flash_left_ = 0.0f;
    float flash_peak_ = 0.0f;
    bool self_cooking_ = false;
    std::vector<ChatLine> chat_lines_;
    std::vector<PingMsg> pings_;
    std::vector<SprayPlacedMsg> sprays_;
    std::optional<std::string> pending_map_change_;
    std::vector<FireEventMsg> fire_events_;
    std::vector<HitConfirmMsg> hit_confirms_;
    std::vector<PlayerDamagedMsg> damage_events_;
    std::vector<DeathEvent> death_events_;
    std::vector<PlayerRespawnedMsg> respawn_events_;
};

}  // namespace game
