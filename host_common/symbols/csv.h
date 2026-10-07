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
// This is exactly what tools/ghidra/ExportSymbols.java writes: it quotes a field only if it contains a
// comma, a double quote or a newline (for example a disassembly like "MOV EAX,FS:[0x28]"), and ragged rows
// are rejected so a truncated or hand-edited export is caught at load time.
bool parse_csv(std::string_view text, CsvTable& out, std::string& err);
bool load_csv(const std::filesystem::path& path, CsvTable& out, std::string& err);

// "0x..." as hex or plain decimal; the whole string must be consumed (so "12z" and a bare "0x" fail).
// Addresses in the exports are written as 0x%08X (spec §12.1); ordinals, sizes and slots are decimal.
std::optional<uint32_t> parse_u32(std::string_view s);
// Pairs of hex digits, no separators, either case: the format of the `prologue` and `bytes` columns,
// for example "64A128000000" = 64 A1 28 00 00 00.
bool parse_hex_bytes(std::string_view s, std::vector<uint8_t>& out);
// Formats as 0x%08X, the address format of every symbols/*.csv (spec §12.1).
std::string hex8(uint32_t v);

}  // namespace host::symbols
