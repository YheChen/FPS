#include <array>
#include <catch2/catch_test_macros.hpp>
#include "game/client/results_actions.h"

TEST_CASE("Rematch is scoped to the local match, the host or a matching ballot", "[results]") {
    using namespace game;
    using enum ResultsAction;
    const std::array choices{VoteChoice{"arena01", MatchMode::Tdm},
                             VoteChoice{"arena01", MatchMode::Ffa}};
    const auto exits = [&](bool local, bool host, bool party, bool lobby = false,
                           bool series = false) {
        return results_actions(local, host, party, lobby, series, choices, "arena01",
                               MatchMode::Ffa);
    };
    CHECK(exits(true, false, false).rematch == RestartLocal);
    CHECK(exits(false, true, false).rematch == RestartRoom);
    CHECK(exits(false, true, true).lobby == PartyLobby);
    CHECK(exits(false, true, true, true).lobby == OpenParty);
    CHECK(exits(false, false, true).lobby == OpenParty);
    CHECK(exits(false, true, true, false, true).rematch == None);
    CHECK(exits(false, true, true, false, true).lobby == OpenParty);
    const auto vote = exits(false, false, false);
    CHECK(vote.lobby == Leave);
    CHECK(vote.rematch == VoteRematch);
    CHECK(vote.vote == 1);
    CHECK(results_actions(false, false, false, false, false, choices, "other", MatchMode::Ffa)
              .rematch == None);
}
