// Whether the player has mods: asked by Jet2's file layer (host/files.cpp) before it lists the whole disc for them.
#include <jet2_platform.h>
#include <windows.h>

#include <ctype.h>

#include <string>

#include "text.h"

namespace {

// Entries of the mods folder that Jet2's ModFiles passes over: what the player drew, songs and skins have their own
// readers, and the others are a Mac's.
bool passed_over(std::string name) {
    for (char& c : name) c = char(tolower((unsigned char)c));
    return name[0] == '.' || name == "graffiti" || name == "music" || name == "skins" ||
           name.find("__macosx") != std::string::npos;
}

}  // namespace

namespace jet2 {

bool has_mods(const wchar_t* folder) {
    WIN32_FIND_DATAW entry;
    const HANDLE find = FindFirstFileW((std::wstring(folder) + L"*").c_str(), &entry);
    if (find == INVALID_HANDLE_VALUE) return false;
    bool found = false;
    do found = !passed_over(to_utf8(entry.cFileName));
    while (!found && FindNextFileW(find, &entry));
    FindClose(find);
    return found;
}

}  // namespace jet2
