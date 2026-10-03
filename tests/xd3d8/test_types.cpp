// Xbox D3D structure layouts and header decoders (spec M3a §4.3; notes §B, §C, §E). The layouts are also
// static_asserted in d3d_types.h; these tests check the decoders against values D3D itself writes.
#include <doctest/doctest.h>
#include <xd3d8/d3d_types.h>

#include "formats.h"

using namespace xd3d8;

TEST_CASE("Common fields decode refcount, type and internal references") {
    const DWORD texture = 0x01040001;   // what D3D_CreateTexture writes (notes §C)
    CHECK(common_refcount(texture) == 1);
    CHECK(common_type(texture) == kCommonTypeTexture);
    CHECK((texture & kCommonD3DCreated) != 0);
    const DWORD surface_with_internal_ref = kCommonTypeSurface | kCommonInternalRefOne;
    CHECK(common_internal_refs(surface_with_internal_ref) == 1);
}

TEST_CASE("Format and Size decode the fields D3D's helpers read") {
    // A 256x256 swizzled A8R8G8B8 texture with 9 levels: code 6, dimension 2, levels 9, log2 sizes 8 and 8.
    const DWORD format = (8u << 24) | (8u << 20) | (9u << 16) | (0x06u << 8) | (2u << 4);
    CHECK(format_code(format) == 0x06);
    CHECK(format_dimension(format) == 2);
    CHECK(format_levels(format) == 9);
    CHECK(format_log2_width(format) == 8);
    CHECK(format_log2_height(format) == 8);
    CHECK_FALSE(format_is_cube(format));
    // A linear 640x480 surface with a 1280-byte pitch: Size = (w-1) | (h-1)<<12 | (pitch/64-1)<<24.
    const DWORD size = 639u | (479u << 12) | ((1280u / 64 - 1) << 24);
    CHECK(size_width(size) == 640);
    CHECK(size_height(size) == 480);
    CHECK(size_pitch(size) == 1280);
}

TEST_CASE("format_info follows D3D's per-format table at 0x0019A058") {
    using detail::format_info;
    CHECK(format_info(0x06).bits_per_pixel == 32);   // A8R8G8B8
    CHECK(format_info(0x06).swizzled);
    CHECK(format_info(0x06).renderable);
    CHECK(format_info(0x11).bits_per_pixel == 16);   // LIN_R5G6B5
    CHECK(format_info(0x11).linear);
    CHECK(format_info(0x0C).bits_per_pixel == 4);    // DXT1: neither swizzled nor linear
    CHECK_FALSE(format_info(0x0C).swizzled);
    CHECK_FALSE(format_info(0x0C).linear);
    CHECK(format_info(0x2E).depth);                  // LIN_D24S8
    CHECK(format_info(0x2E).bits_per_pixel == 32);
    CHECK(format_info(0x30).bits_per_pixel == 16);   // LIN_D16
    CHECK_FALSE(format_info(0x0D).known);            // 0 in the table
    CHECK_FALSE(format_info(0x65).known);            // past the table's end
}
