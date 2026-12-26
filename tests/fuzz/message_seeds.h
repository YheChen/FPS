#pragma once

#include <cstddef>
#include <cstdint>
#include <limits>
#include <string>
#include <vector>

#include "engine/net/byte_buffer.h"
#include "game/shared/challenges.h"
#include "game/shared/cosmetics.h"
#include "game/shared/player_class.h"
#include "game/shared/protocol.h"
#include "game/shared/weapon.h"

namespace game {

// Reuse the protocol test fixtures and the current writers. This keeps the
// initial corpus in sync with the wire format without checked-in binaries.
inline std::vector<std::vector<std::uint8_t>> message_seeds() {
    std::vector<std::vector<std::uint8_t>> seeds;
    seeds.reserve(static_cast<std::size_t>(kLastMessageType));
    const auto add = [&](const auto& message) {
        eng::ByteWriter writer;
        write(writer, message);
        seeds.emplace_back(writer.data().begin(), writer.data().end());
    };

    constexpr PlayerClass choice{
        kLmgSlot,
        kRocketSlot,
        GrenadeKind::Flash,
        Perk::Hardline,
        {Attachment::Scope4x, Attachment::Compensator, Attachment::Foregrip, Attachment::Extended}};
    add(ClientHello{"alice", "ABCD", false, std::string(kProfileSecretLength, 'a'), choice});
    add(ServerWelcome{3, 60, 20, 12345, "maps/arena01.glb", Team::B});
    add(ServerReject{RejectReason::ServerFull});
    add(PlayerJoined{5, "bob", Team::B, true});
    add(PlayerLeft{2});
    InputPacket input;
    input.newest_sequence = 100;
    input.client_tick = 555;
    input.view_tick = 272;
    input.snapshot_ack = 288;
    for (std::uint16_t buttons = 1; buttons <= 3; ++buttons) {
        InputCommand command;
        command.yaw = 0.5f;
        command.pitch = -0.3f;
        command.buttons = buttons;
        input.commands.push_back(command);
    }
    add(input);
    Snapshot snapshot;
    snapshot.server_tick = 999;
    snapshot.last_processed_input = 42;
    snapshot.open_doors = 0x80000001u;
    snapshot.players.push_back({1, {1, 2, 3}, {-1, 0, 4}, 0.7f, -0.2f, 1});
    snapshot.players[0].slot = choice.primary;
    snapshot.players[0].parts = choice.primary_parts;
    snapshot.active_class = choice;
    snapshot.objectives.mode = MatchMode::Zombies;
    snapshot.survival = {1, 1};
    snapshot.zombies.push_back(
        {1, ZombieKind::Walker, ZombieState::WindUp, true, {64, 0, -64}, 42});
    add(snapshot);

    add(FireEventMsg{
        2, 1, 0x0A0B0C0Du, {1, 1.6f, 3}, {{{5, 1.2f, -8}, kNoPlayer}, {{6, 1.3f, -8.5f}, 3}}});
    add(PlayerDamagedMsg{1, 0, 75.0f, 25.0f});
    add(PlayerDiedMsg{3, kNoPlayer});
    add(DeathRecapMsg{4, KillSource::Weapon, kSmgSlot, 42.25f, 100.0f, 57.75f});
    add(PlayerRespawnedMsg{4, {1, 2, 3}});
    add(ScoreUpdateMsg{1, 12, 7});
    add(MatchStateMsg{MatchPhase::Ended, 8, 13, 21});
    WeaponStatusMsg status{5, false, 2, 8, false, 1, true};
    status.owned = class_weapons({kShotgunSlot});
    add(status);
    add(LeaderboardMsg{{{"alice", 12, 3, 2, kMaxSurvivalWave}, {"bob", 4, 9, 1}}});
    add(KillCamMsg{3, {{{1, 2, 3}, 0.5f, -0.25f}, {{4, 5, 6}, -1.5f, 0.75f}}});

    const std::string sdp = "v=0\r\no=- 4611731400430051336 2 IN IP4 127.0.0.1\r\ns=-\r\n";
    add(RtcOfferMsg{sdp});
    add(RtcAnswerMsg{sdp});
    add(RtcCandidateMsg{"candidate:1 1 UDP 2130706431 192.168.1.2 54321 typ host", "0"});
    add(ChatSendMsg{"hello"});
    add(ChatMessageMsg{3, "nice shot"});
    add(MapChangeMsg{"maps/arena02.glb"});
    add(GrenadeStateMsg{{{7, 3, {1.5f, 2.5f, -3.5f}, GrenadeKind::Smoke}}});
    add(GrenadeExplodedMsg{0, kNoPlayer, {4, 5, 6}, GrenadeKind::Flash, 0x12345678u});
    add(ObjectiveEventMsg{ObjectiveKind::PointCaptured, 2, 6, Team::B});
    add(HitConfirmMsg{HitKind::Headshot, 7});

    MatchSummaryMsg summary;
    summary.winner = 6;
    summary.rows = {{6, "winner", Team::B, 9, 3, 2, 1034, 81, 32, 4, 4017},
                    {1, "ally", Team::A, 4, 3, 6, 720, 19, 11, 7, 820}};
    summary.most_damage = 6;
    summary.best_accuracy = 6;
    summary.most_objectives = 1;
    add(summary);
    add(VoteCastMsg{2});
    add(VoteTallyMsg{
        {{"maps/arena03.glb", MatchMode::Ctf, 1}, {"maps/arena04.glb", MatchMode::Search, 2}}});
    add(FlashedMsg{0.375f});
    HighlightMsg clip;
    clip.hero = 3;
    clip.score = 250;
    clip.duration_ticks = 120;
    clip.tracks = {{3,
                    "Ace",
                    Team::A,
                    {{0, {1, 2, 3}, 0.5f, -0.25f, kFlagAlive, 2},
                     {120, {4, 5, 6}, 1.0f, 0.2f, kFlagCrouching, 0}}},
                   {1, "Two", Team::B, {{45, {2, 3, 4}, 0.0f, 0.0f, kFlagTeamB, 1}}}};
    clip.events = {{120, 3, kNoPlayer, 2, {4, 5, 6}, {2, 3, 4}}, {120, 3, 1, 0, {}, {}}};
    add(clip);
    add(VoiceFrameMsg{kNoPlayer, 0, {0x00}});
    add(VoiceMuteMsg{0, true});

    const RoomSettingsMsg settings{
        "maps/arena04.glb", MatchMode::Search, kMaxPlayers - 1, 3, false, true, 5, true, true};
    add(settings);
    add(RoomInfoMsg{"WXYZ", true, settings});
    add(PartyActionMsg{PartyAction::Ready});
    add(PartyStateMsg{{{1, false}, {7, true}}, false});
    add(ProfileProgressMsg{7,
                           std::numeric_limits<std::uint32_t>::max(),
                           true,
                           kMaxSurvivalWave,
                           RankTier::Diamond,
                           4,
                           {3, 1, 2},
                           kAllCosmetics,
                           kMaxZombieRound});
    add(RocketExplodedMsg{7, 0x12345678u, {5.5f, 1, -2}, 0x87654321u});
    add(ClassChoiceMsg{choice});
    add(PingRequestMsg{Callout::Help});
    add(PingMsg{2, Callout::Defend, PingKind::Objective, {2, 5, -3}});
    add(MapChunkMsg{2, 0, "{}"});
    add(CompetitionActionMsg{CompetitionAction::Map, 15});
    CompetitionStateMsg competition;
    competition.ready = 0x8001;
    competition.pause_team = 0;
    add(competition);
    ChallengeProgressMsg progress;
    progress.progress.day = 20'000;
    progress.progress.challenges[0] = challenge_definition(progress.progress.day, 0).goal;
    progress.completed = 1;
    add(progress);
    add(EquipCosmeticsMsg{{1, 2, 3}});
    add(SprayRequestMsg{});
    add(SprayPlacedMsg{2, {1.25f, -4.0f, 8.0f}, {0.6f, 0.0f, 0.8f}});

    add(ReportPlayerMsg{kMaxPlayers - 1, ReportReason::Abuse, 7});
    add(AdminRequestMsg{RemoteAction::BanProfile, 456, ReportReason::Cheating, 10080});
    add(AdminPageMsg{RemoteAction::Reports, 42, false, {{1, "A", "one"}, {2, "B", ""}}});
    add(ModerationNoticeMsg{ModerationKind::Warned, ReportReason::Abuse});
    const auto path = custom_map_path("{}");
    add(LibraryRequestMsg{LibraryAction::Report, path, 0, ReportReason::OffensiveName});
    add(LibraryPageMsg{
        LibraryAction::Newest,
        31,
        false,
        {{path, "Map", "Maker", {MatchMode::Ctf, MatchMode::Tdm}, 100000, 3, true, true}}});
    add(LibraryResultMsg{LibraryAction::Download, LibraryStatus::Ok, path});
    return seeds;
}

}  // namespace game
