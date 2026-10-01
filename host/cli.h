#pragma once
#include <filesystem>
#include <optional>
#include <string>

namespace host {

struct Options {
    std::filesystem::path xbe, data, userdata, log_file, symbols;
    bool check_layout = false;
};

extern const char* const kUsage;

// Parses jsrf.exe's command line (spec §12.2 item 8). On error returns nullopt and sets err.
std::optional<Options> parse_cli(int argc, char** argv, const std::filesystem::path& exe_dir, std::string& err);

// Directory containing the running executable.
std::filesystem::path exe_dir();

}  // namespace host
