// UTF-8 to wchar_t and back (2 or 4 byte wchar_t, whichever the unit is built with).
#pragma once

#include <stddef.h>

#include <string>

namespace jet2 {

std::string to_utf8(const wchar_t* text, size_t length);
std::string to_utf8(const wchar_t* text);
std::wstring to_wide(const char* text, size_t length);
std::wstring to_wide(const char* text);

}  // namespace jet2
