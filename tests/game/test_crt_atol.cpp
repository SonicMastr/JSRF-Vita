// The CRT's _atol and isspace (spec M12-D11), on guest memory holding a C-locale ctype table and the strings.
#include <doctest/doctest.h>

#include <cstdint>
#include <cstring>
#include <string>

#include "crt/atol.h"
#include "guest_memory.h"
#include "kernel_fake.h"

namespace crt = game::crt;
using test_support::GuestMemory;

namespace {

constexpr xmem::GuestAddr kTable = 0x00230000;     // a ctype table of 2-byte entries; _pctype points at it
constexpr xmem::GuestAddr kStrings = 0x00231000;

// The CRT's globals and a C-locale table: _SPACE (8) for 0x09-0x0D and 0x20, as libcmt's _ctype has them.
class AtolFixture : public GuestMemory {
  public:
    AtolFixture() : GuestMemory(0x0022F000, 0x00232000), kernel(*this, 0x00231800, 0x00232000) {
        at<uint32_t>(crt::kCtypeTable) = kTable;
        at<uint32_t>(crt::kMbCurMax) = 1;
        for (uint32_t c : {0x09u, 0x0Au, 0x0Bu, 0x0Cu, 0x0Du, 0x20u}) at<uint16_t>(kTable + c * 2) = 0x08;
        at<uint16_t>(kTable + '5' * 2) = 0x84;   // a digit's bits (_DIGIT | _HEX): not a space
    }
    xmem::GuestAddr text(const char* s) {
        std::memcpy(xmem::host<char>(kStrings), s, std::strlen(s) + 1);
        return kStrings;
    }
    test_support::FakeKernel kernel;
};

}  // namespace

TEST_CASE("crt: isspace returns the _SPACE bit (8) of the ctype entry for 0-0xFF, and 0 above") {
    AtolFixture f;
    CHECK(crt::is_space(' ') == 8u);
    CHECK(crt::is_space('\t') == 8u);
    CHECK(crt::is_space('\r') == 8u);
    CHECK(crt::is_space('5') == 0u);     // entry 0x84: other bits, not _SPACE
    CHECK(crt::is_space(0) == 0u);
    CHECK(crt::is_space(0x120) == 0u);   // 0x20 + 0x100: out of the table's range, not read
}

TEST_CASE("crt: atol skips spaces, takes one sign, and reads digits until the first other character") {
    AtolFixture f;
    CHECK(crt::atol(f.text("  -123abc")) == -123);
    CHECK(crt::atol(f.text("+42")) == 42);
    CHECK(crt::atol(f.text("\t\n7")) == 7);
    CHECK(crt::atol(f.text("12 34")) == 12);
    CHECK(crt::atol(f.text("")) == 0);
    CHECK(crt::atol(f.text("-")) == 0);
    CHECK(crt::atol(f.text(" x5")) == 0);
    CHECK(crt::atol(f.text("--5")) == 0);   // one sign only: the second '-' is not a digit
}

TEST_CASE("crt: atol wraps in 32 bits, as the original's multiply-add does") {
    AtolFixture f;
    CHECK(crt::atol(f.text("2147483647")) == 2147483647);
    CHECK(crt::atol(f.text("2147483648")) == INT32_MIN);       // 0x80000000
    CHECK(crt::atol(f.text("-2147483648")) == INT32_MIN);      // NEG of 0x80000000
    CHECK(crt::atol(f.text("4294967296")) == 0);               // 2^32 wraps to 0
    CHECK(crt::atol(f.text("99999999999")) == 1215752191);     // 99,999,999,999 - 23 * 2^32
}

TEST_CASE("crt: atol_bytes parses bytes the C++ holds as atol parses guest memory") {
    AtolFixture f;
    // A copy the C++ holds (text's $x codes copy their digits to the stack in the original): the same parse.
    const uint8_t copy[] = {' ', '-', '9', '0', '7', 0};
    CHECK(crt::atol_bytes(copy) == -907);
    const uint8_t wraps[] = {'4', '2', '9', '4', '9', '6', '7', '2', '9', '7', 0};
    CHECK(crt::atol_bytes(wraps) == 1);   // 2^32 + 1
}

TEST_CASE("crt: a multibyte locale stops the program (spec M11-D4)") {
    AtolFixture f;
    f.at<uint32_t>(crt::kMbCurMax) = 2;
    CHECK(test_support::stop_message([] { crt::is_space(' '); }).find("isspace: a multibyte locale") !=
          std::string::npos);
}
