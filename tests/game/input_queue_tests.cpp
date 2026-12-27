#include <cstdint>
#include <map>

#include <catch2/catch_test_macros.hpp>

#include "game/shared/input_queue.h"

namespace {
using namespace game;

struct Stream {
    std::map<std::uint32_t, InputCommand> pending;
    InputTiming timing;
    InputCommand applied;
    void queue(std::uint32_t seq, InputCommand cmd = {}) {
        cmd.sequence = seq;
        pending.emplace(seq, cmd);
    }
    std::uint32_t tick() {
        if (const auto cmd = pop_input(pending, applied.sequence, applied, timing))
            applied = *cmd;
        return applied.sequence;
    }
};

TEST_CASE("Short input batches and reordered packets are played in order", "[input][stutter]") {
    Stream input;
    for (std::uint32_t seq = 1; seq <= 300; seq += 3) {
        input.queue(seq + 1);
        input.queue(seq);
        input.queue(seq + 2);
        CHECK(input.tick() == seq);
        CHECK(input.tick() == seq + 1);
        CHECK(input.tick() == seq + 2);
    }
    input.queue(302);
    CHECK(input.tick() == 300u);
    input.queue(301);
    CHECK(input.tick() == 301u);
    CHECK(input.tick() == 302u);
}

TEST_CASE("Coalescing held inputs preserves tap, aim, release, purchase and switch",
          "[input][stutter]") {
    Stream input;
    for (std::uint32_t seq = 1; seq <= 8; ++seq) {
        InputCommand cmd;
        cmd.yaw = 0.1f * static_cast<float>(seq);
        input.queue(seq, cmd);
    }
    InputCommand fire;
    set_button(fire, Button::Fire, true);
    fire.yaw = 1.0f;
    input.queue(9, fire);
    input.queue(10);
    InputCommand use;
    set_button(use, Button::Use, true);
    input.queue(11, use);
    input.queue(12, InputCommand{.purchase = BuyItem::Rifle});
    input.queue(13);
    input.queue(14, InputCommand{.weapon_slot = 1});
    input.queue(15);
    CHECK(input.tick() == 1u);
    CHECK(input.tick() == 2u);
    CHECK(input.tick() == 8u);
    CHECK(input.applied.yaw == 0.8f);
    for (std::uint32_t seq = 9; seq <= 15; ++seq)
        CHECK(input.tick() == seq);
    CHECK(input.pending.empty());
    for (std::uint32_t seq = 16; seq <= 22; ++seq)
        input.queue(seq, InputCommand{.purchase = BuyItem::Rifle});
    for (std::uint32_t seq = 16; seq <= 22; ++seq)
        CHECK(input.tick() == seq);
}

TEST_CASE("Backlog recovery never jumps across an input hole", "[input][stutter]") {
    Stream input;
    for (std::uint32_t seq = 1; seq <= 10; ++seq)
        if (seq != 6)
            input.queue(seq);
    CHECK(input.tick() == 1u);
    CHECK(input.tick() == 2u);
    CHECK(input.tick() == 5u);
    for (int i = 0; i < 5; ++i)
        CHECK(input.tick() == 5u);
    CHECK(input.tick() == 7u);
}
}  // namespace
