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
