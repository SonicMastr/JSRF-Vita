#pragma once
// Makes a directory link for tests that check links are never followed. A symbolic link needs a privilege (or
// Developer Mode) on Windows, a junction needs nothing, so the junction is the fallback. Returns false if neither
// can be created; the caller then skips its test.
#include <cstdlib>
#include <filesystem>
#include <string>
#include <system_error>

inline bool make_directory_link(const std::filesystem::path& link, const std::filesystem::path& target) {
    std::error_code ec;
    std::filesystem::create_directory_symlink(target, link, ec);
    if (!ec) return true;
#ifdef _WIN32
    // "mklink /J" is a cmd.exe built-in; std::system runs through cmd.exe.
    const std::string command = "mklink /J \"" + link.string() + "\" \"" + target.string() + "\" > nul 2>&1";
    return std::system(command.c_str()) == 0 && std::filesystem::exists(link, ec);
#else
    return false;
#endif
}
