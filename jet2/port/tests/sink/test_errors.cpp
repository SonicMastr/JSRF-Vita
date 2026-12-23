#include <string>
#include <vector>

#include "doctest.h"
#include "errors.h"

using jet2::gxm::note_result;

TEST_CASE("errors: every failure is counted and each call is logged once") {
    std::vector<std::string> lines;
    jet2::gxm::set_error_log(
        [](void* context, const char* line) { static_cast<std::vector<std::string>*>(context)->push_back(line); },
        &lines);
    const uint32_t before = jet2::gxm::failed_calls();
    CHECK(note_result("aCall", 0));
    CHECK(note_result("aCall", 5));
    CHECK_FALSE(note_result("aCall", static_cast<int>(0x80290006u)));
    CHECK_FALSE(note_result("aCall", static_cast<int>(0x80290006u)));
    CHECK_FALSE(note_result("anotherCall", -1));
    CHECK(jet2::gxm::failed_calls() == before + 3);
    CHECK(lines == std::vector<std::string>{"gxm: aCall failed with 0x80290006 (logged once)",
                                            "gxm: anotherCall failed with 0xffffffff (logged once)"});
    jet2::gxm::set_error_log(nullptr, nullptr);
}
