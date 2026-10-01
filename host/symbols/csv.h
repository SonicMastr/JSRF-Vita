#pragma once
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace host::symbols {

struct CsvTable {
    std::vector<std::string> header;
    std::vector<std::vector<std::string>> rows;
    // Index of the named column, or -1.
    int col(std::string_view name) const;
};

// RFC 4180 subset: comma separated; fields may be double-quoted with "" escapes; LF or CRLF line ends.
// The first record is the header; every row must have exactly as many fields.
bool parse_csv(std::string_view text, CsvTable& out, std::string& err);
bool load_csv(const std::filesystem::path& path, CsvTable& out, std::string& err);

// "0x..." as hex or plain decimal; the whole string must be consumed.
std::optional<uint32_t> parse_u32(std::string_view s);
// Pairs of hex digits, no separators.
bool parse_hex_bytes(std::string_view s, std::vector<uint8_t>& out);
// Formats as 0x%08X.
std::string hex8(uint32_t v);

}  // namespace host::symbols
