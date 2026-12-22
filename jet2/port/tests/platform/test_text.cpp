// The Win32 string, code page, rectangle and number functions the game and host call.
#include <windows.h>

#include <string>

#include "doctest.h"

TEST_CASE("lstr functions") {
    char text[32];
    CHECK(lstrcpyA(text, "abc") == text);
    lstrcatA(text, "def");
    CHECK(std::string(text) == "abcdef");
    CHECK(lstrlenA(text) == 6);
    CHECK(lstrlenA(nullptr) == 0);
    CHECK(lstrcmpA("a", "b") < 0);
    CHECK(lstrcmpiA("ABC", "abc") == 0);
}

TEST_CASE("wsprintfA with Windows' formats") {
    char text[64];
    CHECK(wsprintfA(text, "%s-%02d-%x %ld", "a", 7, 255, (LONG)-3) == 10);
    CHECK(std::string(text) == "a-07-ff -3");
    wsprintfA(text, "%I64d %I64u %08X", (LONGLONG)-5000000000ll, (ULONGLONG)5000000000ull, 0xabcu);
    CHECK(std::string(text) == "-5000000000 5000000000 00000ABC");
    wsprintfA(text, "100%% %c", 'x');
    CHECK(std::string(text) == "100% x");
}

TEST_CASE("_gcvt writes so many significant digits") {
    char text[32];
    CHECK(std::string(_gcvt(3.14159265, 4, text)) == "3.142");
}

TEST_CASE("code page conversions are UTF-8 both ways") {
    const wchar_t* wide = L"a\u00e9\u20ac";
    char narrow[16];
    CHECK(WideCharToMultiByte(CP_ACP, 0, wide, -1, nullptr, 0, nullptr, nullptr) == 7);
    CHECK(WideCharToMultiByte(CP_UTF8, 0, wide, -1, narrow, 16, nullptr, nullptr) == 7);
    CHECK(std::string(narrow) == "a\xc3\xa9\xe2\x82\xac");
    wchar_t back[16];
    CHECK(MultiByteToWideChar(CP_UTF8, 0, narrow, -1, back, 16) == 4);
    CHECK(std::wstring(back) == wide);
    CHECK(WideCharToMultiByte(CP_UTF8, 0, wide, 1, narrow, 16, nullptr, nullptr) == 1);
    CHECK(WideCharToMultiByte(CP_UTF8, 0, wide, -1, narrow, 3, nullptr, nullptr) == 0);
    CHECK(GetLastError() == ERROR_INSUFFICIENT_BUFFER);
    CHECK(MultiByteToWideChar(CP_UTF8, 0, "abc", -1, back, 2) == 0);
}

TEST_CASE("rectangles") {
    RECT a, b;
    CHECK(SetRect(&a, 1, 2, 3, 4) == TRUE);
    CHECK(CopyRect(&b, &a) == TRUE);
    OffsetRect(&b, 10, 10);
    CHECK(b.left == 11);
    CHECK(b.bottom == 14);
    CHECK(PtInRect(&a, POINT{1, 2}) == TRUE);
    CHECK(PtInRect(&a, POINT{3, 2}) == FALSE);
    CHECK(MessageBeep(MB_OK) == TRUE);
}
