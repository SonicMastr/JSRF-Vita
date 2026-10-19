#pragma once
// C99's printf length modifiers for a C library whose formatter does not read them: the PS Vita's newlib.
//
// VitaSDK builds newlib without _WANT_IO_C99_FORMATS (its newlib.h: "/* #undef _WANT_IO_C99_FORMATS */"; long long is
// in, _WANT_IO_LONG_LONG 1). Its formatter (vfprintf.c) then knows neither the length modifiers z, j and t nor the
// conversion F: it prints such a conversion's letters as text and takes no argument for it, so "%zu bytes" prints "zu
// bytes", and every later conversion reads the argument meant for the one before (a later %s reads a number as a
// pointer). libs/xplat/src/vita/printf_wrap.cpp wraps newlib's formatters at link time and hands them the format
// rewritten here: each z, j and t spelled with the modifier newlib does read for an integer of the same size, and each F
// as f. The arguments are untouched, and they are passed as before: a vararg of one size is passed the same way whatever
// its integer type. This file is portable, so its tests run on every host.
//
// Not rewritten, because no spelling newlib reads means the same; nothing in the repository uses them: %a and %A (no
// hex-float conversion), positional arguments ("%1$d", no _WANT_IO_POS_ARGS) and hh (newlib reads it as h: a value
// outside the char range prints whole, and %hhn would store a short).
#include <cstddef>
#include <cstdint>

namespace xplat::detail {

// The length modifier that reads an integer argument of `bytes` bytes on this target: "" (int), "l" (long) or "ll"
// (long long), the first that fits; nullptr when no integer type has that size.
constexpr const char* integer_length_for(size_t bytes) {
    return bytes == sizeof(int)         ? ""
           : bytes == sizeof(long)      ? "l"
           : bytes == sizeof(long long) ? "ll"
                                        : nullptr;
}

// What z (size_t), j (intmax_t) and t (ptrdiff_t) are rewritten to.
struct C99Lengths {
    const char* z;
    const char* j;
    const char* t;
};
// This build's target: on the Vita (ILP32, AAPCS) z and t become "" and j "ll".
constexpr C99Lengths kTargetC99Lengths{integer_length_for(sizeof(size_t)), integer_length_for(sizeof(intmax_t)),
                                       integer_length_for(sizeof(ptrdiff_t))};
static_assert(kTargetC99Lengths.z && kTargetC99Lengths.j && kTargetC99Lengths.t,
              "size_t, intmax_t and ptrdiff_t each have the size of int, long or long long");

struct C99Rewrite {
    size_t length = 0;      // of the whole rewritten format, the terminating NUL not counted
    bool changed = false;   // a z, j, t or F was rewritten; false: the format can be passed on as it is
};

// Rewrites `format`: in every conversion the length modifier z, j or t becomes `lengths`' spelling of it, and the
// conversion F becomes f (it differs only in printing infinities and NaNs in capitals). Everything else is copied as it
// is: text, %%, flags, field widths and precisions, and conversions with other length modifiers. Writes at most
// `capacity` bytes into `out` (nothing when it is null), the terminating NUL included, as snprintf does; the result's
// length says how large `out` must be.
C99Rewrite rewrite_c99_format(const char* format, char* out, size_t capacity,
                              const C99Lengths& lengths = kTargetC99Lengths);

// The format a wrapped formatter passes on: `format` itself when it needs no rewriting (the common case, which copies
// nothing; a null format too), else its rewrite, held here (on the stack up to kInlineBytes, else on the heap).
// out_of_memory() is true when the rewrite needed heap memory and there was none; c_str() is then null.
class C99Format {
public:
    static constexpr size_t kInlineBytes = 256;

    explicit C99Format(const char* format, const C99Lengths& lengths = kTargetC99Lengths);
    ~C99Format();
    C99Format(const C99Format&) = delete;
    C99Format& operator=(const C99Format&) = delete;

    const char* c_str() const { return text_; }
    bool out_of_memory() const { return out_of_memory_; }

private:
    char inline_[kInlineBytes];
    char* heap_ = nullptr;
    const char* text_ = nullptr;
    bool out_of_memory_ = false;
};

}  // namespace xplat::detail
