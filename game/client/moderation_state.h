#pragma once

#include <cstdint>
#include <optional>
#include <string>

#include "game/shared/protocol.h"

namespace game {

// Receipts live outside the chat log. A chat line cannot grant a role or
// change the reason shown when a connection closes.
class ModerationState {
public:
    bool admin() const { return admin_; }
    bool busy() const { return pending_.has_value() || reporting_; }
    const std::optional<AdminPageMsg>& page() const { return page_; }
    const std::string& feedback() const { return feedback_; }
    const std::string& removal() const { return removal_; }

    bool start_report();
    bool start_request(const AdminRequestMsg& request);
    void receive(AdminPageMsg page);
    void receive(const ModerationNoticeMsg& notice);
    void advance(float dt);

    // A reliable PlayerLeft can be followed by a different person under
    // exactly the same slot and name, even during a single frame.
    void roster_changed() { ++roster_revision_; }
    std::uint32_t roster_revision() const { return roster_revision_; }
    void reset_room();

private:
    void finish();
    bool admin_ = false;
    bool reporting_ = false;
    std::uint32_t roster_revision_ = 0;
    std::optional<AdminPageMsg> page_;
    std::optional<AdminRequestMsg> pending_;
    float timeout_ = 0;
    std::string feedback_;
    std::string removal_;
    float remaining_ = 0;
};

}  // namespace game
