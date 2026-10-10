// Every function the game reaches by address has an adapter (spec M14-D7): each kernel implementation and each D3D8,
// DSOUND and XAPI replacement row carries one, so a native host can call it from translated code. Instantiating them
// is itself a check: the template refuses a parameter or result it cannot carry, and on 32-bit x86 a row whose
// convention differs from the function's type.
#include <doctest/doctest.h>
#include <xapi/input.h>
#include <xapi/time.h>
#include <xapi/xpp.h>
#include <xd3d8/xd3d8.h>
#include <xdsound/xdsound.h>
#include <xkrnl/kernel.h>
#include <xkrnl/xdk_replacement.h>

#include <string>
#include <vector>

namespace {

void check_rows(const char* table, const std::vector<xkrnl::XdkReplacement>& rows) {
    for (const xkrnl::XdkReplacement& row : rows) {
        INFO(table, ": ", row.name);
        CHECK(row.native != nullptr);
    }
}

}  // namespace

TEST_CASE("every kernel implementation and XDK replacement row has an adapter for translated code") {
    for (const xkrnl::Implementation& impl : xkrnl::implementations()) {
        INFO("kernel ordinal ", impl.ordinal);
        CHECK(impl.native != nullptr);
    }
    check_rows("xd3d8", xd3d8::replacements());
    check_rows("xdsound", xdsound::replacements());
    check_rows("xapi input", xapi::input_replacements());
    check_rows("xapi time", xapi::time_replacements());
    check_rows("xapi xpp", xapi::xpp_replacements());
    // The counts the libraries' own table tests hold.
    CHECK(xd3d8::replacements().size() == 92);
    CHECK(xdsound::replacements().size() == 50);
    CHECK(xapi::input_replacements().size() == 9);
}
