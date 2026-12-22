// The small Win32 calls the game and host use: lstr*, wsprintfA, rectangles, MessageBeep and MSVC's _gcvt.
#include <windows.h>

#include <strings.h>

#include <string>

namespace {

// Windows says a 64-bit integer with I64 before its conversion, newlib with ll. Windows' l is 32 bits, which an int is
// everywhere, so it is left out (on the Vita %ld and %d are the same; on a PC they are not).
std::string translate_format(const char* format) {
    std::string out;
    while (const char* percent = strchr(format, '%')) {
        const char* const size = percent + 1 + strspn(percent + 1, "-+ #0123456789.*");
        out.append(format, size);   // the text before it, the % and its flags, width and precision
        format = size;
        if (strncmp(size, "I64", 3) == 0) {
            out += "ll";
            format += 3;
        } else if (size[0] == 'l' && size[1] && strchr("diuxXo", size[1])) {
            format += 1;
        }
        if (*format) out += *format++;   // the conversion, which is another % for a plain one
    }
    return out + format;
}

}  // namespace

extern "C" {

int lstrlenA(const char* text) { return text ? (int)strlen(text) : 0; }
char* lstrcpyA(char* out, const char* text) { return strcpy(out, text); }
char* lstrcatA(char* out, const char* text) { return strcat(out, text); }
int lstrcmpA(const char* a, const char* b) { return strcmp(a, b); }
int lstrcmpiA(const char* a, const char* b) { return strcasecmp(a, b); }

// wsprintf writes at most 1024 characters, the terminator included.
int wvsprintfA(char* out, const char* format, va_list arguments) {
    const int length = vsnprintf(out, 1024, translate_format(format).c_str(), arguments);
    return length < 0 ? 0 : length > 1023 ? 1023 : length;
}

int wsprintfA(char* out, const char* format, ...) {
    va_list arguments;
    va_start(arguments, format);
    const int length = wvsprintfA(out, format, arguments);
    va_end(arguments);
    return length;
}

char* _gcvt(double value, int digits, char* text) {
    sprintf(text, "%.*g", digits, value);
    return text;
}

BOOL SetRect(RECT* rect, int left, int top, int right, int bottom) {
    *rect = {left, top, right, bottom};
    return TRUE;
}

BOOL CopyRect(RECT* out, const RECT* in) {
    *out = *in;
    return TRUE;
}

BOOL MessageBeep(UINT) { return TRUE; }

}  // extern "C"
