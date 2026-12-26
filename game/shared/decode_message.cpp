#include "game/shared/protocol.h"

#include <cstdint>
#include <span>

#include "engine/net/byte_buffer.h"

namespace game {

bool decode_message(std::span<const std::uint8_t> bytes) {
    eng::ByteReader reader{bytes};
    const auto type = read_message_type(reader);
    if (!type)
        return false;

    const auto complete = [&](const auto& message) {
        return message.has_value() && reader.finished();
    };
    // No default, so adding a message requires selecting its decoder too.
    switch (*type) {
        case MessageType::ClientHello:
            return complete(read_client_hello(reader));
        case MessageType::ServerWelcome:
            return complete(read_server_welcome(reader));
        case MessageType::ServerReject:
            return complete(read_server_reject(reader));
        case MessageType::PlayerJoined:
            return complete(read_player_joined(reader));
        case MessageType::PlayerLeft:
            return complete(read_player_left(reader));
        case MessageType::Input:
            return complete(read_input_packet(reader));
        case MessageType::Snapshot:
            return complete(read_snapshot(reader));
        case MessageType::FireEvent:
            return complete(read_fire_event(reader));
        case MessageType::PlayerDamaged:
            return complete(read_player_damaged(reader));
        case MessageType::PlayerDied:
            return complete(read_player_died(reader));
        case MessageType::DeathRecap:
            return complete(read_death_recap(reader));
        case MessageType::PlayerRespawned:
            return complete(read_player_respawned(reader));
        case MessageType::ScoreUpdate:
            return complete(read_score_update(reader));
        case MessageType::MatchState:
            return complete(read_match_state(reader));
        case MessageType::WeaponStatus:
            return complete(read_weapon_status(reader));
        case MessageType::Leaderboard:
            return complete(read_leaderboard(reader));
        case MessageType::KillCam:
            return complete(read_kill_cam(reader));
        case MessageType::RtcOffer:
            return complete(read_rtc_offer(reader));
        case MessageType::RtcAnswer:
            return complete(read_rtc_answer(reader));
        case MessageType::RtcCandidate:
            return complete(read_rtc_candidate(reader));
        case MessageType::ChatSend:
            return complete(read_chat_send(reader));
        case MessageType::ChatMessage:
            return complete(read_chat_message(reader));
        case MessageType::MapChange:
            return complete(read_map_change(reader));
        case MessageType::GrenadeState:
            return complete(read_grenade_state(reader));
        case MessageType::GrenadeExploded:
            return complete(read_grenade_exploded(reader));
        case MessageType::ObjectiveEvent:
            return complete(read_objective_event(reader));
        case MessageType::HitConfirm:
            return complete(read_hit_confirm(reader));
        case MessageType::MatchSummary:
            return complete(read_match_summary(reader));
        case MessageType::VoteCast:
            return complete(read_vote_cast(reader));
        case MessageType::VoteTally:
            return complete(read_vote_tally(reader));
        case MessageType::Flashed:
            return complete(read_flashed(reader));
        case MessageType::Highlight:
            return complete(read_highlight(reader));
        case MessageType::VoiceFrame:
            return complete(read_voice_frame(reader));
        case MessageType::VoiceMute:
            return complete(read_voice_mute(reader));
        case MessageType::RoomSettings:
            return complete(read_room_settings(reader));
        case MessageType::RoomInfo:
            return complete(read_room_info(reader));
        case MessageType::PartyAction:
            return complete(read_party_action(reader));
        case MessageType::PartyState:
            return complete(read_party_state(reader));
        case MessageType::ProfileProgress:
            return complete(read_profile_progress(reader));
        case MessageType::RocketExploded:
            return complete(read_rocket_exploded(reader));
        case MessageType::ClassChoice:
            return complete(read_class_choice(reader));
        case MessageType::PingRequest:
            return complete(read_ping_request(reader));
        case MessageType::Ping:
            return complete(read_ping(reader));
        case MessageType::MapChunk:
            return complete(read_map_chunk(reader));
        case MessageType::CompetitionAction:
            return complete(read_competition_action(reader));
        case MessageType::CompetitionState:
            return complete(read_competition_state(reader));
        case MessageType::ChallengeProgress:
            return complete(read_challenge_progress(reader));
        case MessageType::EquipCosmetics:
            return complete(read_equip_cosmetics(reader));
        case MessageType::SprayRequest:
            return complete(read_spray_request(reader));
        case MessageType::SprayPlaced:
            return complete(read_spray_placed(reader));
        case MessageType::ReportPlayer:
            return complete(read_report_player(reader));
        case MessageType::AdminRequest:
            return complete(read_admin_request(reader));
        case MessageType::AdminPage:
            return complete(read_admin_page(reader));
        case MessageType::ModerationNotice:
            return complete(read_moderation_notice(reader));
        case MessageType::LibraryRequest:
            return complete(read_library_request(reader));
        case MessageType::LibraryPage:
            return complete(read_library_page(reader));
        case MessageType::LibraryResult:
            return complete(read_library_result(reader));
    }
    return false;
}

}  // namespace game
