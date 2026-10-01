#pragma once
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace host {

// Reads a whole file into memory. On failure returns false and sets err.
bool read_file(const std::filesystem::path& path, std::vector<uint8_t>& out, std::string& err);
bool read_text_file(const std::filesystem::path& path, std::string& out, std::string& err);

}  // namespace host
