#pragma once
// Builds a small synthetic XBE in memory for parser/loader tests.
// Headers at file 0x0..0x1000 (VA 0x10000); one section ".text" at file 0x1000 (VA 0x11000).
// Within the header, a virtual address maps to file offset VA - 0x10000 (the headers are mapped at the base
// address), so the certificate at VA 0x10200 is built at file offset 0x200, and so on. The header field
// offsets (0x104, 0x118, ...) are the XBE header layout that host_common/xbe/xbe.cpp documents.
#include <cstdint>
#include <cstring>
#include <vector>

#include "xbe/xbe.h"

struct XbeBuilder {
    bool debug_keys = false;  // encode entry/thunk with the debug XOR keys instead of the retail ones
    uint32_t section_virtual_size = 0x100;
    uint32_t section_raw_size = 0x100;
    // Arbitrary addresses inside the single section (VA 0x11000..0x11100): entry at +0x10, thunk table at
    // +0x40, TLS directory at +0x80.
    uint32_t entry = 0x00011010;
    uint32_t thunk = 0x00011040;
    uint32_t tls_dir = 0x00011080;

    std::vector<uint8_t> build() const {
        using namespace host::xbe;
        // File = 0x1000 bytes of headers followed by the section's raw data.
        std::vector<uint8_t> f(0x1000 + section_raw_size, 0);
        auto w32 = [&](size_t off, uint32_t v) { std::memcpy(&f[off], &v, 4); };
        auto w16 = [&](size_t off, uint16_t v) { std::memcpy(&f[off], &v, 2); };
        w32(0x000, kMagic);
        w32(0x104, 0x00010000);  // base
        w32(0x108, 0x1000);      // size of headers
        w32(0x10C, 0x2000);      // size of image
        w32(0x118, 0x00010200);  // certificate address (VA; file offset 0x200)
        w32(0x11C, 1);           // section count
        w32(0x120, 0x00010300);  // section headers (file offset 0x300)
        // The header stores the entry point and thunk address XOR-ed with the retail or debug key.
        w32(0x128, entry ^ (debug_keys ? kEntryKeyDebug : kEntryKeyRetail));
        w32(0x12C, tls_dir);
        w32(0x130, 0x00010000);  // stack size (the real game's header value, spec §4)
        w32(0x158, thunk ^ (debug_keys ? kThunkKeyDebug : kThunkKeyRetail));
        w32(0x160, 1);           // library count
        w32(0x164, 0x00010400);  // library versions (file offset 0x400)
        // Certificate (file 0x200).
        // Offsets within the certificate: 0x08 title id, 0x0C title name (UTF-16), 0x9C allowed media,
        // 0xA0 region, 0xAC version. The title id here is synthetic; the real JSRF one is 0x5345000A (spec §4).
        w32(0x200 + 0x08, 0x4553000A);
        const char16_t title[] = u"JSRF";
        for (size_t i = 0; i < 4; ++i) w16(0x200 + 0x0C + 2 * i, uint16_t(title[i]));
        w32(0x200 + 0x9C, 2);    // allowed media
        w32(0x200 + 0xA0, 1);    // region
        w32(0x200 + 0xAC, 1);    // version
        // Section header (file 0x300): flags, virtual address, virtual size, raw address (file offset of the
        // data), raw size, then the VA of the name string (file 0x500).
        w32(0x300 + 0x00, kSectionPreload | kSectionExecutable);
        w32(0x300 + 0x04, 0x00011000);
        w32(0x300 + 0x08, section_virtual_size);
        w32(0x300 + 0x0C, 0x1000);
        w32(0x300 + 0x10, section_raw_size);
        w32(0x300 + 0x14, 0x00010500);
        std::memcpy(&f[0x500], ".text", 6);  // 6 bytes = the name plus its NUL terminator
        // Library version (file 0x400), 16 bytes: 8-byte name field (7 letters + NUL here), then major,
        // minor, build and flags as uint16. 4134 = 0x1026 is the XDK build the real game uses (spec §4);
        // the flags value is arbitrary.
        std::memcpy(&f[0x400], "XAPILIB", 8);
        w16(0x408, 1);
        w16(0x40A, 0);
        w16(0x40C, 4134);
        w16(0x40E, 0x4001);
        // Section raw data: a byte pattern (7 is coprime with 256, so i*7+1 takes a different value for each
        // of 256 consecutive i, and a shifted or truncated copy shows up in tests), then the thunk table and
        // the TLS directory written over it.
        for (uint32_t i = 0; i < section_raw_size; ++i) f[0x1000 + i] = uint8_t(i * 7 + 1);
        const uint32_t th = 0x1000 + (thunk - 0x11000);
        // Thunk entries are 0x80000000 | kernel ordinal: 0xBB = 187 NtClose, 0x9C = 156 KeTickCount.
        w32(th + 0, 0x800000BB);  // NtClose
        w32(th + 4, 0x8000009C);  // KeTickCount
        w32(th + 8, 0);           // a zero entry ends the table
        // TLS directory (24 bytes). Empty template and a 0x0C zero fill, like the real game (spec §4).
        const uint32_t t = 0x1000 + (tls_dir - 0x11000);
        w32(t + 0x00, 0);           // raw start
        w32(t + 0x04, 0);           // raw end
        w32(t + 0x08, 0x00011090);  // index address
        w32(t + 0x0C, 0);           // callbacks
        w32(t + 0x10, 0x0C);        // zero fill
        w32(t + 0x14, 0);           // characteristics
        return f;
    }
};
