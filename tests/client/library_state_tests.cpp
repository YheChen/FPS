#include "game/client/library_state.h"

#include <string>
#include <string_view>

#include <catch2/catch_test_macros.hpp>

#include "engine/net/byte_buffer.h"
#include "game/shared/box_map.h"
#include "game/shared/protocol.h"

namespace {
using namespace game;

MapTransfer transfer_of(std::string_view json) {
    MapTransfer transfer;
    for (const auto& chunk : map_chunks(json)) {
        eng::ByteWriter writer;
        write(writer, chunk);
        eng::ByteReader reader{writer.data()};
        REQUIRE(read_message_type(reader) == MessageType::MapChunk);
        transfer.receive(reader);
    }
    return transfer;
}

LibraryEntry courtyard() {
    const auto map = starter_box_map();
    return {custom_map_path(write_box_map(map)), map.name, map.author, map.modes};
}

TEST_CASE("Clients require a complete hash match and playable geometry for each arrival",
          "[library][client]") {
    const auto json = write_box_map(starter_box_map());
    const auto path = custom_map_path(json);
    auto transfer = transfer_of(json);
    REQUIRE(take_checked_map(transfer, path));
    CHECK_FALSE(take_checked_map(transfer, path));
    transfer = transfer_of(json);
    CHECK_FALSE(take_checked_map(transfer, custom_map_path("{}")));
    auto invalid = starter_box_map();
    invalid.markers.clear();
    const auto bytes = write_box_map(invalid);
    REQUIRE_FALSE(bytes.empty());
    transfer = transfer_of(bytes);
    CHECK_FALSE(take_checked_map(transfer, custom_map_path(bytes)));
}

TEST_CASE("A library preview must match the listing and disappears on a pushed removal",
          "[library][client]") {
    LibraryState library;
    const auto item = courtyard();
    LibraryPageMsg page{LibraryAction::Popular, 2, false, {item}};
    library.receive(page);
    CHECK_FALSE(library.page());
    REQUIRE(library.begin({LibraryAction::Popular, {}, 2}, false));
    library.receive({LibraryAction::Newest, 2, false, {item}});
    CHECK(library.busy());
    library.receive(page);
    REQUIRE(library.entry(item.map));
    CHECK_FALSE(library.begin({LibraryAction::Remove, item.map}, false));
    auto wrong = page;
    wrong.items.front().author = "Unrelated";
    library.receive(wrong);
    REQUIRE(library.begin({LibraryAction::Download, item.map}, false));
    auto transfer = transfer_of(write_box_map(starter_box_map()));
    const LibraryResultMsg done{LibraryAction::Download, LibraryStatus::Ok, item.map};
    library.receive(done, transfer);
    CHECK_FALSE(library.preview(item.map));
    library.receive(page);
    REQUIRE(library.begin({LibraryAction::Download, item.map}, false));
    transfer = transfer_of(write_box_map(starter_box_map()));
    library.receive(done, transfer);
    REQUIRE(library.preview(item.map));
    CHECK(library.preview(item.map)->name == item.name);
    page.items.clear();
    library.receive(page);
    CHECK_FALSE(library.preview(item.map));
    CHECK_FALSE(library.entry(item.map));
    CHECK_FALSE(library.begin({LibraryAction::Feature, item.map}, true));
}

TEST_CASE("A vote needs a completed map and changes counts only on a matching receipt",
          "[library][client]") {
    LibraryState library;
    const auto item = courtyard();
    REQUIRE(library.begin({}, false));
    library.receive({LibraryAction::Newest, 0, false, {item}});
    const LibraryRequestMsg vote{LibraryAction::Vote, item.map};
    CHECK_FALSE(library.begin(vote, false));
    library.finished(item.map);
    REQUIRE(library.begin(vote, false));
    CHECK_FALSE(library.begin(vote, false));
    MapTransfer none;
    library.receive({LibraryAction::Vote, LibraryStatus::Ok, custom_map_path("{}")}, none);
    REQUIRE(library.busy());
    library.receive({LibraryAction::Vote, LibraryStatus::Denied, item.map}, none);
    REQUIRE(library.entry(item.map));
    CHECK_FALSE(library.entry(item.map)->voted);
    REQUIRE(library.begin(vote, false));
    library.receive({LibraryAction::Vote, LibraryStatus::Ok, item.map}, none);
    CHECK(library.entry(item.map)->voted);
    CHECK(library.entry(item.map)->votes == 1);
    CHECK_FALSE(library.can_vote(item.map));
    CHECK_FALSE(library.begin(vote, false));
    REQUIRE(library.begin({LibraryAction::Report, item.map, 0, ReportReason::Abuse}, false));
    library.advance(13);
    CHECK_FALSE(library.busy());
    CHECK(library.feedback().contains("No reply"));
}

TEST_CASE("Shared match presets reserve human seats and keep special modes playable",
          "[library][client]") {
    const auto item = courtyard();
    const auto solo = library_setup(item, MatchMode::Tdm, 1);
    CHECK(solo.ready_up);
    CHECK(solo.map == item.map);
    CHECK(solo.bots == 5);
    CHECK(library_setup(item, MatchMode::Tdm, kMaxPlayers - 1).bots == 1);
    CHECK(library_setup(item, MatchMode::Duel, 1).bots == 1);
    CHECK(library_setup(item, MatchMode::Duel, 2).bots == 0);
    CHECK(library_setup(item, MatchMode::Survival, 1).bots == 0);
    CHECK(library_setup(item, MatchMode::Zombies, 1).bots == 0);
    CHECK(library_setup(item, MatchMode::Zombies, 8).bots == 0);
}

}  // namespace
