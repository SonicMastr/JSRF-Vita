// The colour packers (0x001560C0, 0x00156050) and the material table's colour read (0x00150D90), on guest memory.
#include <doctest/doctest.h>

#include <cstdint>
#include <cstring>

#include "draw/draw.h"
#include "guest_memory.h"

namespace dr = game::draw;

namespace {

float from_bits(uint32_t bits) {
    float f;
    std::memcpy(&f, &bits, 4);
    return f;
}

}  // namespace

TEST_CASE("colour: pack_rgb and pack_argb put each channel times 255, rounded, in its byte") {
    const dr::ColourValue c{1.0f, 0.0f, 0.5f, 0.25f};
    // 255, 0, 127.5 -> 128 (CVTSS2SI rounds a tie to even), 63.75 -> 64.
    CHECK(dr::pack_rgb(&c) == 0x00FF0080u);
    CHECK(dr::pack_argb(&c) == 0x40FF0080u);
    // Ties to even after the float store: the exact products x * 255 (exact at the x87's 53 bits) are 2.50000009,
    // 3.50000003 and 126.50000006, just above the ties, and only storing them as floats (FSTP dword) makes them 2.5, 3.5
    // and 126.5, which CVTSS2SI then rounds to even. So these also check that the product is stored as a float before
    // it is rounded: rounded from the double, the first and third would give 3 and 127. The alpha 0.5 is 127.5 exactly.
    const dr::ColourValue ties{from_bits(0x3C20A0A1u), from_bits(0x3C60E0E1u), from_bits(0x3EFDFDFEu), 0.5f};
    CHECK(dr::pack_rgb(&ties) == 0x0002047Eu);    // 2, 4, 126
    CHECK(dr::pack_argb(&ties) == 0x8002047Eu);   // alpha 128
}

TEST_CASE("colour: a channel out of 0-255 is not clamped: its bits spill into the higher channels") {
    // r = 510 (0x1FE) reaches bit 24; b = -1 (0xFFFFFFFF) sets every bit, as the original's ORs leave them.
    const dr::ColourValue over{2.0f, 0.0f, 0.0f, 0.0f};
    CHECK(dr::pack_rgb(&over) == 0x01FE0000u);
    const dr::ColourValue under{0.0f, 0.0f, -1.0f / 255.0f, 0.0f};
    CHECK(dr::pack_rgb(&under) == 0xFFFFFFFFu);
    const dr::ColourValue green_under{0.0f, -1.0f / 255.0f, 0.0f, 0.0f};
    CHECK(dr::pack_rgb(&green_under) == 0xFFFFFF00u);
    const dr::ColourValue alpha_over{0.0f, 0.0f, 0.0f, 2.0f};
    CHECK(dr::pack_argb(&alpha_over) == 0xFE000000u);   // 510 << 24 keeps its low byte
}

namespace {

struct MaterialFixture : test_support::GuestMemory {
    static constexpr xmem::GuestAddr kTable = 0x00265000, kOut = 0x00267000, kSelf = 0x00267800;
    MaterialFixture() : GuestMemory(0x00264000, 0x00268000) {
        at<uint32_t>(dr::kMaterialTablePointer) = kTable;
        // Record 2: distinct colours, so each selector's choice shows.
        dr::MaterialRecord& r = record(2);
        r.diffuse = {1.0f, 0.0f, 0.5f, 0.25f};     // ARGB 0x40FF0080
        r.ambient = {0.0f, 1.0f, 0.0f, 9.0f};      // RGB 0x0000FF00
        r.specular = {0.0f, 0.0f, 1.0f, 9.0f};     // RGB 0x000000FF
        r.emissive = {1.0f, 1.0f, 0.0f, 9.0f};     // RGB 0x00FFFF00
        r.power = 12.5f;
        std::memset(r.unknown_0x44, 0x5A, sizeof r.unknown_0x44);
        std::memset(&at<uint8_t>(kOut), 0xAA, 0x80);
    }
    dr::MaterialRecord& record(uint32_t i) { return at<dr::MaterialRecord>(kTable + i * 0x50); }
    uint32_t get(uint32_t selector) { return dr::get_material_colour(kSelf, 2, selector, &at<uint32_t>(kOut)); }
};

}  // namespace

TEST_CASE("colour: get_material_colour packs the colour each one-colour selector names into the dword") {
    struct Case {
        uint32_t selector, value;
    };
    const Case cases[] = {{1, 0x40FF0080u}, {2, 0x000000FFu}, {4, 0x0000FF00u}, {8, 0x00FFFF00u}, {0x10, 0x41480000u}};
    for (const Case& c : cases) {
        CAPTURE(c.selector);
        MaterialFixture f;
        CHECK(f.get(c.selector) == 0u);
        CHECK(f.dword(MaterialFixture::kOut) == c.value);
        CHECK(f.dword(MaterialFixture::kOut + 4) == 0xAAAAAAAAu);   // one dword
    }
}

TEST_CASE("colour: selector 0x20 writes the five packed values, 0x100 the record's first 0x44 bytes") {
    MaterialFixture f;
    CHECK(f.get(0x20) == 0u);
    CHECK(f.dword(MaterialFixture::kOut) == 0x40FF0080u);        // diffuse, ARGB
    CHECK(f.dword(MaterialFixture::kOut + 4) == 0x000000FFu);    // specular (+0x20)
    CHECK(f.dword(MaterialFixture::kOut + 8) == 0x0000FF00u);    // ambient (+0x10)
    CHECK(f.dword(MaterialFixture::kOut + 12) == 0x00FFFF00u);   // emissive (+0x30)
    CHECK(f.dword(MaterialFixture::kOut + 16) == 0x41480000u);   // power, the dword as it is
    CHECK(f.dword(MaterialFixture::kOut + 20) == 0xAAAAAAAAu);

    MaterialFixture g;
    CHECK(g.get(0x100) == 0u);
    CHECK(std::memcmp(&g.at<uint8_t>(MaterialFixture::kOut), &g.record(2), 0x44) == 0);
    CHECK(g.dword(MaterialFixture::kOut + 0x44) == 0xAAAAAAAAu);   // REP MOVSD of 0x11 dwords, no more
}

TEST_CASE("colour: any other selector is E_INVALIDARG and writes nothing") {
    for (uint32_t selector : {0u, 3u, 5u, 6u, 7u, 9u, 0x11u, 0x40u, 0x80u, 0x101u, 0x200u, 0xFFFFFFFFu}) {
        CAPTURE(selector);
        MaterialFixture f;
        CHECK(f.get(selector) == dr::kInvalidArgument);
        CHECK(f.dword(MaterialFixture::kOut) == 0xAAAAAAAAu);
    }
}
