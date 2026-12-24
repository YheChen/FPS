#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string_view>

#include "game/client/settings.h"
#include "game/shared/attachments.h"

namespace game {

class NetClient;

// One row of the class picker. Stock is always first. Populate the list
// from the same data that validates the choice at spawn.
struct AttachmentOptions {
    std::array<Attachment, kAttachmentChoices.size()> values{};
    std::size_t count = 1;
    std::size_t index = 0;

    AttachmentOptions(std::uint8_t weapon, Socket socket, Attachment equipped) {
        for (const auto part : kAttachmentChoices) {
            if (part != Attachment::None && attachment_allowed(weapon, part) &&
                attachment_spec(part)->socket == socket) {
                if (part == equipped)
                    index = count;
                values[count++] = part;
            }
        }
    }
};

std::string_view perk_name(Perk perk);
std::string_view perk_description(Perk perk);

bool can_choose_class(const NetClient& net);
void update_class_picker(NetClient& net, Settings& settings, const eng::InputState& input,
                         bool touch_change);
void draw_class_picker(const NetClient& net, const Settings& settings, bool touch, bool gamepad);

}  // namespace game
