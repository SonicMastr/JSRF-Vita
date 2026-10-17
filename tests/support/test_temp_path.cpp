// The shared temporary-directory helper (tests/support/temp_path.h). Tests that wrote to a fixed name under the system
// temporary directory collided when two test processes ran at once (two presets, two worktrees); TempDir claims a
// directory no other TempDir, in this process or another, can hold.
#include <doctest/doctest.h>

#include <filesystem>
#include <fstream>
#include <memory>
#include <string>

#include "temp_path.h"

namespace fs = std::filesystem;

TEST_CASE("TempDir claims a fresh existing directory under the system temporary directory") {
    test_support::TempDir dir("claim");
    CHECK(fs::is_directory(dir.path()));
    CHECK(fs::is_empty(dir.path()));
    CHECK(fs::equivalent(dir.path().parent_path(), fs::temp_directory_path()));
    CHECK(dir.path().filename().string().find("claim") != std::string::npos);
}

TEST_CASE("Two TempDir objects with the same label get different directories") {
    test_support::TempDir first("same");
    test_support::TempDir second("same");
    CHECK(first.path() != second.path());
    CHECK(fs::is_directory(first.path()));
    CHECK(fs::is_directory(second.path()));
}

TEST_CASE("TempDir removes its directory and whatever the test put in it when destroyed") {
    fs::path kept;
    {
        test_support::TempDir dir("remove");
        kept = dir.path();
        fs::create_directories(kept / "nested");
        std::ofstream(kept / "nested" / "file.txt") << "x";
        REQUIRE(fs::exists(kept / "nested" / "file.txt"));
    }
    CHECK_FALSE(fs::exists(kept));
}

TEST_CASE("Destroying one TempDir leaves the other alone") {
    auto first = std::make_unique<test_support::TempDir>("pair");
    test_support::TempDir second("pair");
    const fs::path first_path = first->path();
    first.reset();
    CHECK_FALSE(fs::exists(first_path));
    CHECK(fs::is_directory(second.path()));
}

TEST_CASE("TempDir never reuses a directory that already exists") {
    // A directory left behind by a crashed run (or taken by another process) is skipped, not shared.
    test_support::TempDir first("taken");
    test_support::TempDir second("taken");
    const fs::path marker = first.path() / "marker.txt";
    std::ofstream(marker) << "x";
    CHECK(fs::exists(marker));
    CHECK_FALSE(fs::exists(second.path() / "marker.txt"));
}
