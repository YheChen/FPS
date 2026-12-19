#include "game/client/moderation_state.h"

#include <algorithm>
#include <format>
#include <string_view>
#include <utility>

namespace game {
namespace {

bool matches_page(RemoteAction action, RemoteAction page) {
    switch (action) {
        case RemoteAction::Warn:
        case RemoteAction::Kick:
        case RemoteAction::Mute:
        case RemoteAction::Ban:
        case RemoteAction::BanProfile:
            return page == RemoteAction::Players;
        case RemoteAction::Resolve:
            return page == RemoteAction::Reports;
        case RemoteAction::Unban:
            return page == RemoteAction::Bans;
        case RemoteAction::Map:
            return page == RemoteAction::Maps;
        default:
            return false;
    }
}

}  // namespace

bool ModerationState::start_report() {
    if (busy() || !removal_.empty())
        return false;
    reporting_ = true;
    timeout_ = 8;
    return true;
}

bool ModerationState::start_request(const AdminRequestMsg& request) {
    if (!admin_ || busy() || !removal_.empty())
        return false;
    if (request.action <= RemoteAction::Maps) {
        page_.reset();
    } else if (!page_ || !matches_page(request.action, page_->page) ||
               std::none_of(page_->items.begin(), page_->items.end(),
                            [&](const auto& item) { return item.id == request.target; })) {
        return false;
    }
    pending_ = request;
    timeout_ = 8;
    return true;
}

void ModerationState::finish() {
    pending_.reset();
    reporting_ = false;
    timeout_ = 0;
}

void ModerationState::receive(AdminPageMsg page) {
    // A late page after revocation, a timeout or a room reset cannot
    // repopulate the panel. Only the server can confer a role.
    if (!admin_ || !pending_ || pending_->action != page.page || pending_->target != page.index)
        return;
    page_ = std::move(page);
    finish();
}

void ModerationState::receive(const ModerationNoticeMsg& notice) {
    const std::string_view reason = report_reason_name(notice.reason);
    switch (notice.kind) {
        case ModerationKind::AdminGranted:
            admin_ = true;
            feedback_ = "Admin access granted. Open Players in the match menu.";
            break;
        case ModerationKind::AdminRevoked:
            admin_ = false;
            page_.reset();
            finish();
            feedback_ = "Admin access removed.";
            break;
        case ModerationKind::Reported:
            feedback_ = std::format("Report received ({})", reason);
            finish();
            break;
        case ModerationKind::Warned:
            feedback_ = std::format("Server warning ({})", reason);
            break;
        case ModerationKind::Kicked:
        case ModerationKind::Banned:
            removal_ =
                std::format("You were {} from the server ({}).",
                            notice.kind == ModerationKind::Kicked ? "kicked" : "banned", reason);
            admin_ = false;
            page_.reset();
            finish();
            break;
        case ModerationKind::Done:
            feedback_ = "Admin action completed.";
            page_.reset();
            finish();
            break;
        case ModerationKind::Denied:
            feedback_ = "The server declined this request.";
            finish();
            break;
        case ModerationKind::SlowDown:
            feedback_ = reporting_ ? "Wait 30 seconds between reports."
                                   : "Please wait before trying again.";
            finish();
            break;
    }
    remaining_ = 5;
}

void ModerationState::advance(float dt) {
    if (remaining_ > 0 && (remaining_ -= dt) <= 0)
        feedback_.clear();
    if (busy() && (timeout_ -= dt) <= 0) {
        finish();
        page_.reset();
        feedback_ = "No reply from the server. Refresh before trying again.";
        remaining_ = 5;
    }
}

void ModerationState::reset_room() {
    roster_changed();
    page_.reset();
    finish();
}

}  // namespace game
