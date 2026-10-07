#pragma once
// Parser for Xbox executables (XBE). Field offsets: spec §4 and the XBE header layout.
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace host::xbe {

// The first four file bytes, "XBEH", read as a little-endian uint32.
constexpr uint32_t kMagic = 0x48454258;
// The XBE header stores the entry point and the kernel thunk table address XOR-ed with a key, so the raw
// field is not a usable address. Retail and debug/dev-kit XBEs use different keys; this game is retail
// (spec §4: entry key 0xA8FC57AB, thunk key 0x5B6D40B6). Decoding tries retail first, then debug (spec §6.2 step 1).
constexpr uint32_t kEntryKeyRetail = 0xA8FC57AB;
constexpr uint32_t kEntryKeyDebug = 0x94859D4B;
constexpr uint32_t kThunkKeyRetail = 0x5B6D40B6;
constexpr uint32_t kThunkKeyDebug = 0xEFB1F152;
// Bits of a section header's flags field (XBE_SECTION_HEADER.SectionFlags).
constexpr uint32_t kSectionWritable = 0x1;
constexpr uint32_t kSectionPreload = 0x2;
constexpr uint32_t kSectionExecutable = 0x4;
// sizeof(XBE_SECTION_HEADER): flags, virtual address/size, raw address/size, name pointer, reference
// counts and a 20-byte SHA-1 digest.
constexpr uint32_t kSectionHeaderSize = 0x38;

struct Section {
    std::string name;
    uint32_t flags = 0, virtual_address = 0, virtual_size = 0, raw_address = 0, raw_size = 0;
};

struct LibraryVersion {
    std::string name;
    uint16_t major = 0, minor = 0, build = 0, flags = 0;
};

// The 24-byte TLS directory, identical in layout to IMAGE_TLS_DIRECTORY32 (spec §4: the game's is at
// 0x001E0C2C). Addresses are virtual addresses in the XBE.
struct Tls {
    // The template for each thread's TLS data is [raw_start, raw_end); the block is then zero-extended by
    // zero_fill bytes. index_address is where the startup code stores the TLS index (see tls_index()).
    uint32_t raw_start, raw_end, index_address, callback_address, zero_fill, characteristics;
};

// The fields of XBE_CERTIFICATE (pointed to by the header's certificate address) that the host uses.
struct Certificate {
    uint32_t title_id = 0;
    std::u16string title_name;
    uint32_t allowed_media = 0, region = 0, ratings = 0, disk_number = 0, version = 0;
};

struct Image {
    // base/size_of_headers/size_of_image/cert_address/tls_address/stack_size come straight from the header;
    // entry_point and kernel_thunk_address are the decoded (un-XOR-ed) addresses. All are virtual addresses
    // except the sizes. Spec §4 lists the values for the real game.
    uint32_t base = 0, size_of_headers = 0, size_of_image = 0, cert_address = 0, stack_size = 0, tls_address = 0;
    uint32_t entry_point = 0, kernel_thunk_address = 0;
    bool debug_keys = false;  // true when the entry/thunk addresses only decoded with the debug keys
    Certificate cert;
    std::vector<Section> sections;
    std::vector<LibraryVersion> libraries;
    std::optional<Tls> tls;
    std::span<const uint8_t> file;  // the parsed buffer; the caller keeps it alive

    // File bytes backing [va, va+len) in the headers or a section's raw data; empty if not file-backed
    // (for example the zero-filled tail of a section, where virtual_size > raw_size).
    std::span<const uint8_t> bytes_at(uint32_t va, uint32_t len) const;
    // The section whose [virtual_address, virtual_address + virtual_size) contains va, or nullptr.
    const Section* section_containing(uint32_t va) const;
};

// Parses an XBE. On failure returns false and sets err.
bool parse(std::span<const uint8_t> file, Image& out, std::string& err);

// TLS index the XBE startup code computes and stores at Tls::index_address (spec §4). It is negative:
// -(align16(raw size + zero fill) + 4) / 4, which is -5 for this game (data 0, zero fill 0x0C).
// Xbox code looks the block up through [fs:[0x04] + index*4] (spec §4), and fs:[0x04] is the fake KPCR's
// StackBase, which xkrnl sets to the end of the thread's TLS area (TlsData + tls_block_size), so the block
// pointer is the area's first dword (spec M2 §4.3).
int32_t tls_index(const Tls& tls);
// Bytes of per-thread TLS storage: align16(raw size + zero fill) + 4. xkrnl computes the same size itself
// (detail::xapi_tls_size) from the template it is given; this one is kept for tests and host-side checks.
uint32_t tls_block_size(const Tls& tls);

}  // namespace host::xbe
