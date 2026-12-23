// The port's switches for the call engine (spec M30-D9): the mode by name and the ring's size.
#include <string>
#include <vector>

#include "doctest.h"
#include "option.h"

using jet2::calls::Mode;
using jet2::calls::Options;

namespace {

std::vector<std::string> s_reports;

Options read(const char* option, const char* environment, const char* ring_kb) {
    s_reports.clear();
    return jet2::calls::read_options(option, environment, ring_kb,
                                     [](const char* line) { s_reports.emplace_back(line); });
}

}  // namespace

TEST_CASE("option: with nothing given the device layer has its thread and the ring has 512 KB") {
    for (const char* none : {static_cast<const char*>(nullptr), ""}) {
        const Options options = read(none, none, none);
        CHECK(options.mode == Mode::Thread);
        CHECK(options.ring_bytes == 512 * 1024);   // two frames of records (spec M30-D20)
        CHECK(s_reports.empty());
    }
}

TEST_CASE("option: the modes by name, JET2_DEVICE_THREAD before --device-thread") {
    CHECK(read("inline", nullptr, nullptr).mode == Mode::Inline);
    CHECK(read("thread", nullptr, nullptr).mode == Mode::Thread);
    CHECK(read("check", nullptr, nullptr).mode == Mode::Check);
    CHECK(read(nullptr, "thread", nullptr).mode == Mode::Thread);
    CHECK(read("check", "thread", nullptr).mode == Mode::Thread);
    CHECK(read("check", "", nullptr).mode == Mode::Check);
    CHECK(s_reports.empty());
}

TEST_CASE("option: a name that is no mode is reported and the mode is the default") {
    CHECK(read("inlined", nullptr, nullptr).mode == Mode::Thread);
    CHECK(s_reports == std::vector<std::string>{"calls: no device thread mode inlined: inline, thread or check"});
    CHECK(read("inline", "Inline", nullptr).mode == Mode::Thread);   // the environment's name stands first, and is none
    CHECK(s_reports.size() == 1);
}

TEST_CASE("option: the ring's KB are kept in 64 to 1024, and what is not a number is reported") {
    CHECK(read(nullptr, nullptr, "64").ring_bytes == 64 * 1024);
    CHECK(read(nullptr, nullptr, "256").ring_bytes == 256 * 1024);
    CHECK(read(nullptr, nullptr, "1024").ring_bytes == 1024 * 1024);
    CHECK(s_reports.empty());

    CHECK(read(nullptr, nullptr, "16").ring_bytes == 64 * 1024);
    CHECK(s_reports == std::vector<std::string>{"calls: JET2_CALL_RING_KB 16: 64 is used (64 to 1024)"});
    CHECK(read(nullptr, nullptr, "4096").ring_bytes == 1024 * 1024);
    CHECK(s_reports.size() == 1);

    for (const char* bad : {"big", "128KB", "-1", " 128"}) {
        CAPTURE(bad);
        CHECK(read(nullptr, nullptr, bad).ring_bytes == 512 * 1024);
        CHECK(s_reports.size() == 1);
    }
}
