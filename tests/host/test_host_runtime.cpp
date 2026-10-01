#include <doctest/doctest.h>

#include <memory>
#include <vector>

#include "runtime/host_runtime.h"
#include "xbe_builder.h"

using namespace host;

TEST_CASE("HostRuntime keeps a copy of the XBE header (spec §12.2 item 3)") {
    const auto file = XbeBuilder{}.build();
    // The test builds a throwaway runtime; only boot() uses the never-freed HostRuntime::create().
    auto runtime = std::make_unique<runtime::HostRuntime>();
    std::string err;
    REQUIRE_MESSAGE(runtime->load_xbe(file, err), err);

    const xbe::Image& img = runtime->image();
    REQUIRE(img.size_of_headers == 0x1000);
    const std::vector<uint8_t>& copy = runtime->xbe_header_copy();
    // The headers are mapped at the base address, so the copy is exactly file bytes [0, size_of_headers).
    CHECK(copy == std::vector<uint8_t>(file.begin(), file.begin() + img.size_of_headers));

    // The copy is independent of the file buffer: it has its own storage.
    CHECK(copy.data() != runtime->xbe_file().data());
    // And the runtime's own file buffer is what the parsed image refers to.
    CHECK(img.file.data() == runtime->xbe_file().data());
}

TEST_CASE("HostRuntime::load_xbe reports a malformed XBE and keeps no header copy") {
    auto runtime = std::make_unique<runtime::HostRuntime>();
    std::string err;
    CHECK_FALSE(runtime->load_xbe(std::vector<uint8_t>(16, 0), err));
    CHECK_FALSE(err.empty());
    CHECK(runtime->xbe_header_copy().empty());
}
