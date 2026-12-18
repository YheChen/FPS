#pragma once

#include <cstdint>
#include <optional>

#include "game/shared/cosmetics.h"

namespace game {

// Only the preview belongs to the menu. Re-read the other two slots from
// the last server update, even when the player changed tabs mid-request.
class CosmeticPicker {
public:
    CosmeticKind kind() const { return kind_; }
    void select(CosmeticKind kind) {
        if (kind != kind_) {
            kind_ = kind;
            preview_.reset();
        }
    }

    void preview(std::uint8_t id) {
        if (id <= kCosmeticCount)
            preview_ = id;
    }
    std::uint8_t active(Cosmetics equipped) const { return slot(equipped); }
    std::uint8_t selected(Cosmetics equipped) const { return preview_.value_or(active(equipped)); }

    bool unlocked(std::uint16_t owned, std::uint8_t id) const {
        return id == 0 || (owned & cosmetic_bit(kind_, id)) != 0;
    }

    std::optional<Cosmetics> proposal(Cosmetics equipped, std::uint16_t owned) const {
        auto choice = equipped;
        slot(choice) = selected(equipped);
        if (choice == equipped || !owns_cosmetics(owned, choice))
            return std::nullopt;
        return choice;
    }

private:
    std::uint8_t& slot(Cosmetics& choice) const {
        if (kind_ == CosmeticKind::Emblem)
            return choice.emblem;
        if (kind_ == CosmeticKind::Spray)
            return choice.spray;
        return choice.skin;
    }
    CosmeticKind kind_ = CosmeticKind::Skin;
    std::optional<std::uint8_t> preview_;
};
}  // namespace game
