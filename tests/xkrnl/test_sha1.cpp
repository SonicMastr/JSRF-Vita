#include <doctest/doctest.h>
#include <xkrnl/functions.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <string>

#include "kernel_fixture.h"

using namespace xkrnl;

namespace {
std::string hex(const uint8_t* p, size_t n) {
    std::string s;
    char b[3];
    for (size_t i = 0; i < n; ++i) {
        std::snprintf(b, sizeof b, "%02x", p[i]);
        s += b;
    }
    return s;
}

std::string sha1_of(const std::string& text, size_t chunk) {
    uint8_t context[116] = {};   // the XDK's A_SHA_CTX size; XAPI reserves exactly this (0x7C - 8) per signature
    uint8_t digest[20] = {};
    XcSHAInit(context);
    for (size_t at = 0; at < text.size(); at += chunk) {
        const size_t n = std::min(chunk, text.size() - at);
        XcSHAUpdate(context, reinterpret_cast<uint8_t*>(const_cast<char*>(text.data() + at)), ULONG(n));
    }
    XcSHAFinal(context, digest);
    return hex(digest, sizeof digest);
}
}  // namespace

TEST_CASE("XcSHA* compute SHA-1 (FIPS 180 test vectors)") {
    KernelFixture f;
    CHECK(sha1_of("", 1) == "da39a3ee5e6b4b0d3255bfef95601890afd80709");
    CHECK(sha1_of("abc", 1) == "a9993e364706816aba3e25717850c26c9cd0d89d");
    CHECK(sha1_of("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq", 7) ==
          "84983e441c3bd26ebaae4aa1f95129e5e54670f1");
    CHECK(sha1_of(std::string(1000000, 'a'), 1000) == "34aa973cd4c4daa4f61eeb2bdbad27316534016f");
}

TEST_CASE("XcSHA* handle the padding boundaries and one big update") {
    KernelFixture f;
    // 55 bytes: the 0x80 byte and the 8-byte length just fit in one block. 56: the length spills into a second
    // block. 64: a whole block of data, then a block of pure padding.
    CHECK(sha1_of(std::string(55, 'a'), 55) == "c1c8bbdc22796e28c0e15163d20899b65621d65a");
    CHECK(sha1_of(std::string(56, 'a'), 56) == "c2db330f6083854c99d4b5bfb6e8f29f201be699");
    CHECK(sha1_of(std::string(64, 'a'), 64) == "0098ba824b5c16427bd7a1122a5a442a25ec644d");
    // The same input in one-byte updates gives the same digests.
    CHECK(sha1_of(std::string(55, 'a'), 1) == "c1c8bbdc22796e28c0e15163d20899b65621d65a");
    CHECK(sha1_of(std::string(64, 'a'), 1) == "0098ba824b5c16427bd7a1122a5a442a25ec644d");
    // The FIPS 180 million-'a' vector in a single update.
    CHECK(sha1_of(std::string(1000000, 'a'), 1000000) == "34aa973cd4c4daa4f61eeb2bdbad27316534016f");
}

TEST_CASE("XcSHAUpdate survives a context that was never initialized") {
    KernelFixture f;
    // The context is guest memory. Garbage in it must not send the host's copy loop past its own buffer.
    uint8_t context[116];
    std::memset(context, 0xFF, sizeof context);
    uint8_t input[200];
    std::memset(input, 'x', sizeof input);
    uint8_t digest[20] = {};
    // An unchecked block_used of 0xFFFFFFFF would make the host copy write far outside its block (a crash on the
    // 64-bit build, silent stack damage on 32-bit), so this is a smoke test.
    XcSHAUpdate(context, input, sizeof input);
    XcSHAFinal(context, digest);
    CHECK(true);   // reaching here without a crash is the check
}
