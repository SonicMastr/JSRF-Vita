#include <doctest/doctest.h>

#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

#include "cli.h"
#include "log.h"

TEST_CASE("log lines carry time, thread and level") {
    CHECK(host::log::format_line(1234, 77, host::log::Level::Error, "TRAP x") == "[1234][77] ERROR: TRAP x");
    CHECK(host::log::format_line(0, 1, host::log::Level::Info, "hi") == "[0][1] INFO: hi");
}

TEST_CASE("parse_cli: --data defaults to the XBE's folder, which is the current folder for a bare filename") {
    const std::filesystem::path exe = "C:/jsrf/bin";
    std::string err;
    {
        // `jsrf --xbe default.xbe`: parent_path() of a bare filename is empty, but the host refuses a --data folder
        // that does not exist, and an empty path does not name one.
        char a0[] = "jsrf", a1[] = "--xbe", a2[] = "default.xbe";
        char* argv[] = {a0, a1, a2};
        auto o = host::parse_cli(3, argv, exe, err);
        REQUIRE_MESSAGE(o, err);
        CHECK(o->data == ".");
    }
    {
        char a0[] = "jsrf", a1[] = "--xbe", a2[] = "game/default.xbe";
        char* argv[] = {a0, a1, a2};
        auto o = host::parse_cli(3, argv, exe, err);
        REQUIRE_MESSAGE(o, err);
        CHECK(o->data == "game");
    }
    {
        char a0[] = "jsrf", a1[] = "--xbe", a2[] = "../game/default.xbe";
        char* argv[] = {a0, a1, a2};
        auto o = host::parse_cli(3, argv, exe, err);
        REQUIRE_MESSAGE(o, err);
        CHECK(o->data == "../game");
    }
}

TEST_CASE("parse_cli applies defaults and validates flags") {
    const std::filesystem::path exe = "C:/jsrf/bin";
    std::string err;
    {
        char a0[] = "jsrf", a1[] = "--xbe", a2[] = "D:/game/default.xbe";
        char* argv[] = {a0, a1, a2};
        auto o = host::parse_cli(3, argv, exe, err);
        REQUIRE_MESSAGE(o, err);
        CHECK(o->xbe == "D:/game/default.xbe");
        CHECK(o->data == "D:/game");
        CHECK(o->userdata == exe / "userdata");
        CHECK(o->log_file == exe / "jsrf.log");
        CHECK(o->symbols == exe / "symbols");
        CHECK_FALSE(o->check_layout);
    }
    {
        char a0[] = "jsrf", a1[] = "--check-layout";
        char* argv[] = {a0, a1};
        auto o = host::parse_cli(2, argv, exe, err);
        REQUIRE(o);
        CHECK(o->check_layout);
    }
    {
        char a0[] = "jsrf", a1[] = "--xbe", a2[] = "x.xbe", a3[] = "--log", a4[] = "out.log", a5[] = "--symbols",
             a6[] = "syms", a7[] = "--data", a8[] = "media", a9[] = "--userdata", a10[] = "ud";
        char* argv[] = {a0, a1, a2, a3, a4, a5, a6, a7, a8, a9, a10};
        auto o = host::parse_cli(11, argv, exe, err);
        REQUIRE(o);
        CHECK(o->log_file == "out.log");
        CHECK(o->symbols == "syms");
        CHECK(o->data == "media");
        CHECK(o->userdata == "ud");
    }
    {
        char a0[] = "jsrf";
        char* argv[] = {a0};
        CHECK_FALSE(host::parse_cli(1, argv, exe, err));
        CHECK(err.find("--xbe") != std::string::npos);
    }
    {
        char a0[] = "jsrf", a1[] = "--bogus";
        char* argv[] = {a0, a1};
        CHECK_FALSE(host::parse_cli(2, argv, exe, err));
    }
    {
        char a0[] = "jsrf", a1[] = "--xbe";
        char* argv[] = {a0, a1};
        CHECK_FALSE(host::parse_cli(2, argv, exe, err));   // missing value
    }
}

TEST_CASE("write_crash and write put complete lines in the log file") {
    const auto path = std::filesystem::temp_directory_path() / "jsrf_test_log_crash.log";
    std::string err;
    REQUIRE_MESSAGE(host::log::init(path, err), err);
    host::log::write(host::log::Level::Info, "before %d", 7);
    host::log::write_crash("CRASH code 0x%08X", 0xC0000005u);
    host::log::flush();

    // The log is opened with read sharing, so we can read it while it is still open.
    std::ifstream in(path, std::ios::binary);
    std::stringstream contents;
    contents << in.rdbuf();
    const std::string text = contents.str();
    in.close();  // an open reader would block the delete below

    // Prefix is "[<ms>][<tid>] ", so check the level+message tail of each line and their order.
    const size_t info_at = text.find("] INFO: before 7\n");
    const size_t crash_at = text.find("] ERROR: CRASH code 0xC0000005\n");
    CHECK(info_at != std::string::npos);
    CHECK(crash_at != std::string::npos);
    CHECK(info_at < crash_at);  // write_crash flushed the earlier buffered line first

    // Release the temp file (re-pointing the logger at NUL closes it) so it can be deleted.
    REQUIRE_MESSAGE(host::log::init("NUL", err), err);
    std::filesystem::remove(path);
}
