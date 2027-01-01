// The speed switches (profile/ab_switch.h): the environment's values, and the change every few seconds.
#include <cstdlib>
#include <string>
#include <vector>

#include "ab_switch.h"
#include "doctest.h"

namespace {
jet2::ab::Switch plain("JET2_TEST_PLAIN"), other("JET2_TEST_OTHER"), rare("JET2_TEST_RARE", false);
std::vector<std::string> said;
void say(const char* line) { said.push_back(line); }

void restart(const char* plain_value, const char* list, const char* seconds) {
    auto set = [](const char* name, const char* value) { value ? setenv(name, value, 1) : unsetenv(name); };
    set("JET2_TEST_PLAIN", plain_value);
    set("JET2_AB", list);
    set("JET2_AB_SECONDS", seconds);
    said.clear();
    jet2::ab::start(&say);
}
}  // namespace

TEST_CASE("without the environment a switch is at its default and nothing is said") {
    restart(nullptr, nullptr, nullptr);
    CHECK(plain.on());
    CHECK_FALSE(rare.on());
    jet2::ab::frame_end(1);
    jet2::ab::frame_end(100000000);
    CHECK(plain.on());
    CHECK(said.empty());
}

TEST_CASE("a value of its own holds for the run") {
    restart("0", nullptr, nullptr);
    CHECK_FALSE(plain.on());
    CHECK(other.on());
    CHECK(said == std::vector<std::string>{"ab: JET2_TEST_PLAIN is off"});
    restart("1", nullptr, nullptr);
    CHECK(plain.on());
}

TEST_CASE("the listed switches change together, the others stay") {
    restart(nullptr, "JET2_TEST_PLAIN,JET2_TEST_RARE", "2");
    said.clear();
    std::vector<bool> seen;
    for (uint64_t second = 1; second <= 7; second++) {
        jet2::ab::frame_end(second * 1000000);
        CHECK(plain.on() == rare.on());
        CHECK(other.on());
        seen.push_back(plain.on());
    }
    CHECK(seen == std::vector<bool>{true, true, false, false, true, true, false});
    CHECK(said == std::vector<std::string>{"ab: on", "ab: off", "ab: on", "ab: off"});
}

TEST_CASE("a name that is only the start of a switch's is not that switch, and the log says so") {
    restart(nullptr, "JET2_TEST_PLAI,JET2_TEST_PLAINS", nullptr);
    CHECK(said == std::vector<std::string>{"ab: JET2_AB names no switch of this program"});
    jet2::ab::frame_end(1);
    jet2::ab::frame_end(9000000);
    CHECK(plain.on());
}

// A caller that has to act before start() (it allocates at the program's start) asks this instead of on().
TEST_CASE("whether a run can have a switch on is read from the environment, before start has") {
    unsetenv("JET2_TEST_PLAIN");
    unsetenv("JET2_TEST_RARE");
    unsetenv("JET2_AB");
    CHECK(plain.can_be_on());
    CHECK_FALSE(rare.can_be_on());
    setenv("JET2_TEST_RARE", "1", 1);
    CHECK(rare.can_be_on());
    setenv("JET2_TEST_RARE", "0", 1);
    setenv("JET2_TEST_PLAIN", "0", 1);
    CHECK_FALSE(rare.can_be_on());
    CHECK_FALSE(plain.can_be_on());
    setenv("JET2_AB", "JET2_TEST_PLAIN,JET2_TEST_RARE", 1);   // listed: it alternates whatever its own variable says
    CHECK(rare.can_be_on());
    CHECK(plain.can_be_on());
    unsetenv("JET2_TEST_PLAIN");
    unsetenv("JET2_TEST_RARE");
    unsetenv("JET2_AB");
}
