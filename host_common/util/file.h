#pragma once
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace host {

// Reads a whole file into memory, byte for byte (no newline translation). On failure returns false and
// sets err.
bool read_file(const std::filesystem::path& path, std::vector<uint8_t>& out, std::string& err);
// Same as read_file but into a string; used for the CSV exports, whose line endings the parser handles itself.
bool read_text_file(const std::filesystem::path& path, std::string& out, std::string& err);

}  // namespace host
