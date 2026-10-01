#pragma once
// Parser for Xbox executables (XBE). Field offsets: spec §4 and the XBE header layout.
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace host::xbe {

constexpr uint32_t kMagic = 0x48454258;  // "XBEH"
constexpr uint32_t kEntryKeyRetail = 0xA8FC57AB;
constexpr uint32_t kEntryKeyDebug = 0x94859D4B;
constexpr uint32_t kThunkKeyRetail = 0x5B6D40B6;
constexpr uint32_t kThunkKeyDebug = 0xEFB1F152;
constexpr uint32_t kSectionWritable = 0x1;
constexpr uint32_t kSectionPreload = 0x2;
constexpr uint32_t kSectionExecutable = 0x4;
constexpr uint32_t kSectionHeaderSize = 0x38;

struct Section {
    std::string name;
    uint32_t flags = 0, virtual_address = 0, virtual_size = 0, raw_address = 0, raw_size = 0;
};

struct LibraryVersion {
    std::string name;
    uint16_t major = 0, minor = 0, build = 0, flags = 0;
};

struct Tls {
    uint32_t raw_start, raw_end, index_address, callback_address, zero_fill, characteristics;
};

struct Certificate {
    uint32_t title_id = 0;
    std::u16string title_name;
    uint32_t allowed_media = 0, region = 0, ratings = 0, disk_number = 0, version = 0;
};

struct Image {
    uint32_t base = 0, size_of_headers = 0, size_of_image = 0, cert_address = 0, stack_size = 0, tls_address = 0;
    uint32_t entry_point = 0, kernel_thunk_address = 0;
    bool debug_keys = false;
    Certificate cert;
    std::vector<Section> sections;
    std::vector<LibraryVersion> libraries;
    std::optional<Tls> tls;
    std::span<const uint8_t> file;  // the parsed buffer; the caller keeps it alive

    // File bytes backing [va, va+len) in the headers or a section's raw data; empty if not file-backed.
    std::span<const uint8_t> bytes_at(uint32_t va, uint32_t len) const;
    // The section whose [virtual_address, virtual_address + virtual_size) contains va, or nullptr.
    const Section* section_containing(uint32_t va) const;
};

// Parses an XBE. On failure returns false and sets err.
bool parse(std::span<const uint8_t> file, Image& out, std::string& err);

// TLS index the XBE startup code computes and stores at Tls::index_address (negative).
int32_t tls_index(const Tls& tls);
// Bytes of per-thread TLS storage: align16(raw size + zero fill) + 4.
uint32_t tls_block_size(const Tls& tls);

}  // namespace host::xbe
