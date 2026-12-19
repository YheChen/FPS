#include "engine/assets/paths.h"

#include <filesystem>
#include <fstream>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "tests/server/temp_dir.h"

namespace {

TEST_CASE("normalize_asset_path canonicalizes separators and dot segments", "[assets]") {
    CHECK(eng::normalize_asset_path("maps/arena01.glb") == "maps/arena01.glb");
    CHECK(eng::normalize_asset_path("maps\\arena01.glb") == "maps/arena01.glb");
    CHECK(eng::normalize_asset_path("./maps/./arena01.glb") == "maps/arena01.glb");
    CHECK(eng::normalize_asset_path("/maps//arena01.glb") == "maps/arena01.glb");
    CHECK(eng::normalize_asset_path("") == "");
}

TEST_CASE("asset_path_escapes_root detects parent traversal", "[assets]") {
    CHECK(eng::asset_path_escapes_root("../secrets.txt"));
    CHECK(eng::asset_path_escapes_root("maps/../../etc/passwd"));
    CHECK_FALSE(eng::asset_path_escapes_root("maps/arena01.glb"));
    CHECK_FALSE(eng::asset_path_escapes_root("maps/..hidden/file"));
}

TEST_CASE("packaged assets take priority over working directory ancestors", "[assets]") {
    using Path = std::filesystem::path;
    const std::vector<Path> expected{"My Game/assets", "repo/build/debug/assets",
                                     "repo/build/assets", "repo/assets"};
    CHECK(eng::asset_root_candidates("My Game/fps_client", "repo/build/debug") == expected);
    CHECK(eng::asset_root_candidates("My Game/fps_server.exe", "repo/build/debug") == expected);
    const std::vector<Path> bundled{"FPS.app/Contents/MacOS/assets",
                                    "FPS.app/Contents/Resources/assets", "other/assets"};
    CHECK(eng::asset_root_candidates("FPS.app/Contents/MacOS/fps_client", "other") == bundled);

    // A directory named MacOS outside a bundle does not add a sibling tree.
    const std::vector<Path> ordinary{"repo/Contents/MacOS/assets", "other/assets"};
    CHECK(eng::asset_root_candidates("repo/Contents/MacOS/tool", "other") == ordinary);
}

TEST_CASE("asset search handles unavailable paths and stops at six development levels",
          "[assets]") {
    using Path = std::filesystem::path;
    const std::vector<Path> development{"repo/build/assets", "repo/assets"};
    CHECK(eng::asset_root_candidates({}, "repo/build") == development);
    CHECK(eng::asset_root_candidates("repo/build/fps_server", "repo/build") == development);
    const std::vector<Path> packaged{"release/assets"};
    CHECK(eng::asset_root_candidates("release/fps_server", {}) == packaged);
    CHECK(eng::asset_root_candidates({}, {}).empty());
    const auto deep = eng::asset_root_candidates({}, "repo/a/b/c/d/e/f");
    REQUIRE(deep.size() == 6);
    CHECK(deep.back() == Path{"repo/a/assets"});
    const auto root = eng::asset_root_candidates({}, "/");
    REQUIRE(root.size() == 1);
    CHECK(root.front() == Path{"/assets"});
}

TEST_CASE("an explicit asset start searches only its own ancestors", "[assets]") {
    const test::TempDir dir;
    const auto source = dir.file("project");
    const auto build = source / "build";
    const auto nested = build / "debug";
    std::filesystem::create_directories(nested);
    std::filesystem::create_directories(source / "assets");
    std::ofstream{nested / "assets"} << "a file is not an asset directory";
    CHECK(eng::find_assets_root(nested) == source / "assets");
    std::filesystem::create_directory(build / "assets");
    CHECK(eng::find_assets_root(nested) == build / "assets");
    const auto isolated = dir.file("isolated/a/b/c/d/e/f");
    std::filesystem::create_directories(isolated);
    CHECK_FALSE(eng::find_assets_root(isolated));
}

TEST_CASE("find_assets_root walks up from the build tree", "[assets]") {
    // Tests run somewhere inside the repo (build/debug/tests); the repo
    // root has assets/.
    const auto root = eng::find_assets_root();
    REQUIRE(root.has_value());
    CHECK(root->filename() == "assets");
    CHECK(std::filesystem::is_directory(*root));
}

}  // namespace
