#include "game/client/moderation_state.h"

#include <cstdint>
#include <initializer_list>
#include <string>

#include <catch2/catch_test_macros.hpp>

#include "game/shared/protocol.h"

namespace {

using namespace game;

TEST_CASE("Only a granted client can request and keep an admin page", "[client][moderation]") {
    ModerationState state;
    const AdminRequestMsg request{RemoteAction::Reports, 2};
    const AdminPageMsg page{RemoteAction::Reports, 2, false, {{7, "Report", "Evidence"}}};
    CHECK_FALSE(state.start_request(request));
    state.receive(page);
    CHECK_FALSE(state.page());
    state.receive(ModerationNoticeMsg{ModerationKind::AdminGranted});
    REQUIRE(state.start_request(request));
    CHECK_FALSE(state.start_request(request));
    state.receive(AdminPageMsg{RemoteAction::Reports, 1, false, {}});
    state.receive(AdminPageMsg{RemoteAction::Players, 2, false, {}});
    CHECK_FALSE(state.page());
    state.receive(page);
    REQUIRE(state.page());
    CHECK_FALSE(state.start_request({RemoteAction::Resolve, 9}));
    CHECK_FALSE(state.start_request({RemoteAction::BanProfile, 7, ReportReason::Abuse, 30}));
    REQUIRE(state.start_request({RemoteAction::Resolve, 7}));
    state.receive(ModerationNoticeMsg{ModerationKind::AdminRevoked});
    CHECK_FALSE(state.admin());
    CHECK_FALSE(state.page());
    CHECK_FALSE(state.busy());
    state.receive(page);
    CHECK_FALSE(state.page());
}

TEST_CASE("Admin selection uses opaque IDs and drops stale evidence on completion or reset",
          "[client][moderation]") {
    ModerationState state;
    state.receive(ModerationNoticeMsg{ModerationKind::AdminGranted});
    for (const auto action : {RemoteAction::Warn, RemoteAction::Kick, RemoteAction::Mute,
                              RemoteAction::Ban, RemoteAction::BanProfile, RemoteAction::Unban,
                              RemoteAction::Map, RemoteAction::Resolve}) {
        const auto page = action == RemoteAction::Unban     ? RemoteAction::Bans
                          : action == RemoteAction::Map     ? RemoteAction::Maps
                          : action == RemoteAction::Resolve ? RemoteAction::Reports
                                                            : RemoteAction::Players;
        REQUIRE(state.start_request({page, 0}));
        state.receive(AdminPageMsg{page, 0, false, {{13, "Target", "Details"}}});
        const bool ban = action == RemoteAction::Ban || action == RemoteAction::BanProfile;
        REQUIRE(state.start_request(
            {action, 13, ReportReason::Other, static_cast<std::uint16_t>(ban ? 60 : 0)}));
        state.receive(ModerationNoticeMsg{ModerationKind::Done});
        CHECK_FALSE(state.page());
        CHECK_FALSE(state.busy());
    }
    REQUIRE(state.start_request({RemoteAction::Maps, 0}));
    state.receive(AdminPageMsg{RemoteAction::Maps, 0, false, {{0, "First map", "TDM"}}});
    REQUIRE(state.start_request({RemoteAction::Map, 0}));
    const auto revision = state.roster_revision();
    state.reset_room();
    CHECK(state.admin());
    CHECK_FALSE(state.busy());
    CHECK_FALSE(state.page());
    CHECK(state.roster_revision() != revision);
}

TEST_CASE("Report feedback distinguishes acceptance, refusal and timeouts",
          "[client][moderation]") {
    ModerationState state;
    REQUIRE(state.start_report());
    CHECK_FALSE(state.start_report());
    state.receive(ModerationNoticeMsg{ModerationKind::Reported, ReportReason::Abuse});
    CHECK(state.feedback().contains(report_reason_name(ReportReason::Abuse)));
    REQUIRE(state.start_report());
    state.receive(ModerationNoticeMsg{ModerationKind::SlowDown});
    CHECK(state.feedback().contains("30 seconds"));
    REQUIRE(state.start_report());
    state.advance(9);
    CHECK_FALSE(state.busy());
    CHECK(state.feedback().contains("No reply"));
    state.advance(6);
    CHECK(state.feedback().empty());
}

TEST_CASE("A kick or ban reason survives the loss of the connection and transient notices",
          "[client][moderation]") {
    for (const auto kind : {ModerationKind::Kicked, ModerationKind::Banned}) {
        ModerationState state;
        state.receive(ModerationNoticeMsg{ModerationKind::Warned, ReportReason::OffensiveName});
        CHECK(state.feedback().contains(report_reason_name(ReportReason::OffensiveName)));
        CHECK(state.removal().empty());
        state.receive(ModerationNoticeMsg{kind, ReportReason::Cheating});
        state.receive(ModerationNoticeMsg{ModerationKind::Denied});
        state.advance(20);
        CHECK(state.removal().contains(kind == ModerationKind::Kicked ? "kicked" : "banned"));
        CHECK(state.removal().contains(report_reason_name(ReportReason::Cheating)));
        CHECK_FALSE(state.start_report());
    }
}

}  // namespace
