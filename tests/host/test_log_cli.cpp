#include <doctest/doctest.h>

#include "cli.h"
#include "log.h"

TEST_CASE("log lines carry time, thread and level") {
    CHECK(host::log::format_line(1234, 77, host::log::Level::Error, "TRAP x") == "[1234][77] ERROR: TRAP x");
    CHECK(host::log::format_line(0, 1, host::log::Level::Info, "hi") == "[0][1] INFO: hi");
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
