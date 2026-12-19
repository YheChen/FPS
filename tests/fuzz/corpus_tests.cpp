#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "tests/fuzz/cases.h"

TEST_CASE("Saved parser inputs replay without the fuzzing runtime", "[corpus]") {
    namespace fs = std::filesystem;
    const fs::path root{FPS_CORPUS_ROOT};
    std::size_t tested = 0;
    for (const auto* kind : {"seeds", "regressions"}) {
        if (!fs::is_directory(root / kind))
            continue;
        for (const auto& folder : fs::directory_iterator(root / kind)) {
            if (!folder.is_directory())
                continue;
            for (const auto& sample : fs::recursive_directory_iterator(folder)) {
                if (!sample.is_regular_file())
                    continue;
                INFO(sample.path().string());
                std::ifstream stream(sample.path(), std::ios::binary);
                REQUIRE(stream.good());
                const std::vector<std::uint8_t> bytes(std::istreambuf_iterator<char>{stream}, {});
                REQUIRE_FALSE(stream.bad());
                REQUIRE(fps_test::exercise(folder.path().filename().string(), bytes));
                ++tested;
            }
        }
    }
    CHECK(tested > 0);
}
