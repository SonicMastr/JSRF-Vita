#include <doctest/doctest.h>
#include <cstdlib>
#include <cstring>
#include <memory>

#include "util/file.h"
#include "xbe/xbe.h"
#include "xbe_builder.h"

using namespace host::xbe;

static uint32_t u32(std::span<const uint8_t> s) {
    uint32_t v = 0;
    std::memcpy(&v, s.data(), 4);
    return v;
}

TEST_CASE("parse reads header, certificate, sections, libraries and TLS") {
    const auto file = XbeBuilder{}.build();
    Image img;
    std::string err;
    REQUIRE_MESSAGE(parse(file, img, err), err);
    CHECK(img.base == 0x10000);
    CHECK(img.entry_point == 0x11010);
    CHECK(img.kernel_thunk_address == 0x11040);
    CHECK_FALSE(img.debug_keys);
    CHECK(img.stack_size == 0x10000);
    CHECK(img.cert.title_id == 0x4553000A);
    CHECK(img.cert.version == 1);
    CHECK(img.cert.region == 1);
    CHECK(img.cert.title_name == u"JSRF");
    REQUIRE(img.sections.size() == 1);
    CHECK(img.sections[0].name == ".text");
    CHECK(img.sections[0].virtual_address == 0x11000);
    REQUIRE(img.libraries.size() == 1);
    CHECK(img.libraries[0].name == "XAPILIB");
    CHECK(img.libraries[0].build == 4134);
    REQUIRE(img.tls.has_value());
    CHECK(img.tls->index_address == 0x11090);
    CHECK(img.tls->zero_fill == 0x0C);
}

TEST_CASE("parse falls back to the debug XOR keys") {
    XbeBuilder b;
    b.debug_keys = true;
    const auto file = b.build();
    Image img;
    std::string err;
    REQUIRE_MESSAGE(parse(file, img, err), err);
    CHECK(img.debug_keys);
    CHECK(img.entry_point == 0x11010);
    CHECK(img.kernel_thunk_address == 0x11040);
}

TEST_CASE("parse rejects malformed input") {
    Image img;
    std::string err;
    auto bad_magic = XbeBuilder{}.build();
    bad_magic[0] = 0;
    CHECK_FALSE(parse(bad_magic, img, err));
    CHECK(err.find("magic") != std::string::npos);

    auto truncated = XbeBuilder{}.build();
    truncated.resize(0x100);  // shorter than the 0x178-byte fixed header
    CHECK_FALSE(parse(truncated, img, err));

    XbeBuilder b;
    // Not inside any section with either XOR key, so neither the retail nor the debug decode is accepted.
    b.entry = 0x00050000;
    CHECK_FALSE(parse(b.build(), img, err));
    CHECK(err.find("entry point") != std::string::npos);
}

TEST_CASE("parse rejects malformed TLS directories") {
    // The synthetic TLS directory is at VA 0x11080 = file 0x1080: raw start +0, raw end +4, zero fill +0x10.
    auto poke = [](uint32_t raw_start, uint32_t raw_end, uint32_t zero_fill) {
        auto f = XbeBuilder{}.build();
        std::memcpy(&f[0x1080], &raw_start, 4);
        std::memcpy(&f[0x1084], &raw_end, 4);
        std::memcpy(&f[0x1090], &zero_fill, 4);
        return f;
    };
    Image img;
    std::string err;

    // (a) inverted range: the wrapped size would otherwise look tiny.
    auto inverted = poke(0x11010, 0x11000, 0x20);
    CHECK_FALSE(parse(inverted, img, err));
    CHECK(err.find("TLS") != std::string::npos);

    // (b) oversized: range plus zero fill exceeds 1 MiB.
    err.clear();
    auto oversized = poke(0x100, 0x200000, 0x20);
    CHECK_FALSE(parse(oversized, img, err));
    CHECK(err.find("TLS") != std::string::npos);

    // (c) range not backed by file data.
    err.clear();
    auto unbacked = poke(0x50000, 0x50010, 0);
    CHECK_FALSE(parse(unbacked, img, err));
    CHECK(err.find("TLS") != std::string::npos);

    // An empty template (as in the real game) with a zero fill still parses.
    auto empty = poke(0, 0, 0x0C);
    CHECK(parse(empty, img, err));
}

TEST_CASE("bytes_at maps header and section addresses") {
    const auto file = XbeBuilder{}.build();
    Image img;
    std::string err;
    REQUIRE(parse(file, img, err));
    CHECK(u32(img.bytes_at(0x10118, 4)) == 0x10200);       // header field: the certificate address (offset 0x118)
    CHECK(u32(img.bytes_at(0x11040, 4)) == 0x800000BB);    // section data
    CHECK(img.bytes_at(0x11100, 1).empty());               // past the section's raw data (0x11000 + raw size 0x100)
    CHECK(img.bytes_at(0x9000, 1).empty());                // below the image
}

TEST_CASE("TLS index and block size follow the XBE startup formula") {
    // The real game: empty template, 0x0C zero fill -> align16(0x0C) = 0x10, index -(0x10 + 4) / 4 = -5, and a
    // block of 0x10 + 4 = 0x14 bytes (spec §4, §6.2 step 6).
    const Tls jsrf{0, 0, 0, 0, 0x0C, 0};
    CHECK(tls_index(jsrf) == -5);
    CHECK(tls_block_size(jsrf) == 0x14);
    // 0x10 bytes of template + 0x10 zero fill = 0x20 (already 16-aligned): index -(0x20 + 4) / 4 = -9, block 0x24.
    const Tls other{0x1000, 0x1010, 0, 0, 0x10, 0};
    CHECK(tls_index(other) == -9);
    CHECK(tls_block_size(other) == 0x24);
}

TEST_CASE("real default.xbe matches the spec facts") {
#if defined(_MSC_VER)
    char* env = nullptr;
    size_t env_len = 0;
    _dupenv_s(&env, &env_len, "JSRF_XBE");  // getenv is deprecated (C4996) under MSVC
    const std::unique_ptr<char, decltype(&std::free)> env_guard(env, &std::free);
    const char* path = env;
#else
    const char* path = std::getenv("JSRF_XBE");
#endif
    if (!path) {
        MESSAGE("JSRF_XBE not set; skipping");
        return;
    }
    std::vector<uint8_t> file;
    std::string err;
    REQUIRE_MESSAGE(host::read_file(path, file, err), err);
    Image img;
    REQUIRE_MESSAGE(parse(file, img, err), err);
    CHECK(img.base == 0x10000);
    CHECK(img.entry_point == 0x00148023);
    CHECK(img.kernel_thunk_address == 0x001C3F60);
    CHECK_FALSE(img.debug_keys);
    // Spec §4: 11 sections (.text, D3D, DSOUND, MMATRIX, XGRPH, XPP, .rdata, .data, DOLBY, $$XTIMAGE, $$XSIMAGE).
    CHECK(img.sections.size() == 11);
    CHECK(img.cert.title_id == 0x5345000A);  // cert bytes 0A 00 45 53 ("SE" = Sega), little-endian
    CHECK(img.cert.version == 1);
    CHECK(img.cert.region == 1);
    CHECK(img.cert.title_name == u"Jet Set Radio Future");
    // Spec §4: seven libraries (XAPILIB, D3D8, DSOUND, XBOXKRNL, LIBCMT, LIBCPMT, XGRAPHC), all XDK build 4134.
    REQUIRE(img.libraries.size() == 7);
    for (const auto& lib : img.libraries) CHECK(lib.build == 4134);
    REQUIRE(img.tls.has_value());
    CHECK(img.tls->index_address == 0x00264850);  // spec §4
    CHECK(img.tls->zero_fill == 0x0C);
    CHECK(tls_index(*img.tls) == -5);
}
