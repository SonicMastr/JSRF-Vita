#include <doctest/doctest.h>

#include <vector>

#include "loader/loader.h"
#include "loader/va_span.h"
#include "xbe/xbe.h"
#include "xbe_builder.h"

using namespace host;

TEST_CASE("VaSpan maps only addresses inside its range") {
    std::vector<uint8_t> buf(0x100);
    const loader::VaSpan s{buf.data(), 0x11000, 0x100};
    CHECK(s.ptr(0x11000, 4) == buf.data());
    CHECK(s.ptr(0x110FC, 4) == buf.data() + 0xFC);
    CHECK(s.ptr(0x110FD, 4) == nullptr);
    CHECK(s.ptr(0x10FFF, 1) == nullptr);
}

TEST_CASE("map_sections copies raw data and zero-fills the virtual tail") {
    XbeBuilder b;
    b.section_virtual_size = 0x200;   // raw is 0x100: the second half must be zeroed
    const auto file = b.build();
    xbe::Image img;
    std::string err;
    REQUIRE_MESSAGE(xbe::parse(file, img, err), err);

    std::vector<uint8_t> mem(0x1000, 0xCC);
    REQUIRE_MESSAGE(loader::map_sections(img, {mem.data(), 0x11000, 0x1000}, err), err);
    for (size_t i = 0; i < 0x100; ++i) REQUIRE(mem[i] == file[0x1000 + i]);
    for (size_t i = 0x100; i < 0x200; ++i) REQUIRE(mem[i] == 0);
    CHECK(mem[0x200] == 0xCC);   // beyond the section: untouched
}

TEST_CASE("map_sections rejects sections outside the destination") {
    const auto file = XbeBuilder{}.build();
    xbe::Image img;
    std::string err;
    REQUIRE(xbe::parse(file, img, err));
    std::vector<uint8_t> mem(0x80);
    CHECK_FALSE(loader::map_sections(img, {mem.data(), 0x11000, 0x80}, err));
    CHECK(err.find(".text") != std::string::npos);
}
