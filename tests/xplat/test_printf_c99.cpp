// The rewrite of C99's printf length modifiers for the PS Vita's newlib (libs/xplat/src/common/printf_c99.h), which
// formats without _WANT_IO_C99_FORMATS: "%zu" there prints "zu" and takes no argument. The desktop stand-in for the
// wrapped formatter is this host's own C99 printf: a rewritten format must print exactly what the original prints, with
// the same arguments, while naming no conversion newlib cannot read.
#include <doctest/doctest.h>

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <string>

#include "common/printf_c99.h"

using namespace xplat::detail;

namespace {

// The Vita's (arm-vita-eabi: ILP32, AAPCS): size_t and ptrdiff_t are int-sized, intmax_t is long long.
constexpr C99Lengths kVitaLengths{"", "ll", ""};

std::string rewritten(const char* format, const C99Lengths& lengths = kTargetC99Lengths) {
    const C99Rewrite measured = rewrite_c99_format(format, nullptr, 0, lengths);
    std::string out(measured.length + 1, '?');
    const C99Rewrite written = rewrite_c99_format(format, &out[0], out.size(), lengths);
    CHECK(written.length == measured.length);
    CHECK(written.changed == measured.changed);
    CHECK(out[measured.length] == '\0');
    out.resize(measured.length);
    return out;
}

// No conversion with a z, j or t length modifier, nor an F conversion, is left (newlib without C99 formats reads
// neither). A small scanner of its own, so that it does not share the rewrite's parser.
bool newlib_reads_all(const std::string& format) {
    for (size_t i = 0; i < format.size(); ++i) {
        if (format[i] != '%') continue;
        size_t at = i + 1;
        while (at < format.size() && std::string("-+ #0'123456789.*$").find(format[at]) != std::string::npos) ++at;
        while (at < format.size() && std::string("hlLq").find(format[at]) != std::string::npos) ++at;
        if (at < format.size() && std::string("zjtF").find(format[at]) != std::string::npos) return false;
        if (at < format.size() && format[at] == '%') i = at;   // "%%" is text
    }
    return true;
}

// The host's C99 printf, from the original format and from its rewrite: they must agree.
template <typename... Arguments>
void prints_the_same(const char* format, Arguments... arguments) {
    char expected[256], got[256];
    const int expected_length = std::snprintf(expected, sizeof expected, format, arguments...);
    const xplat::detail::C99Format rewrite(format);
    REQUIRE(rewrite.c_str() != nullptr);
    CHECK_MESSAGE(newlib_reads_all(rewrite.c_str()), rewrite.c_str());
    const int got_length = std::snprintf(got, sizeof got, rewrite.c_str(), arguments...);
    CHECK_MESSAGE(got_length == expected_length, format << " -> " << rewrite.c_str());
    CHECK_MESSAGE(std::string(got) == std::string(expected), format << " -> " << rewrite.c_str());
}

}  // namespace

TEST_CASE("printf C99: the Vita's spelling of z, j and t is the modifier of the integer type of the same size") {
    CHECK(rewritten("%zu bytes", kVitaLengths) == "%u bytes");
    CHECK(rewritten("%zd %zx %zX %zo", kVitaLengths) == "%d %x %X %o");
    CHECK(rewritten("%jd %ju", kVitaLengths) == "%lld %llu");
    CHECK(rewritten("%td %tu", kVitaLengths) == "%d %u");
    // Flags, widths and precisions stay where they are, before the length.
    CHECK(rewritten("[%-8zu|%08zx|%.3zu|%*zu|%+5jd|% td]", kVitaLengths) == "[%-8u|%08x|%.3u|%*u|%+5lld|% d]");
    // The message that printed "zu bytes" on the devkit (draw_vita.cpp).
    CHECK(rewritten("GXM frame slots: a frame needs %zu bytes, more than two slots hold (%zu usable each)", kVitaLengths) ==
          "GXM frame slots: a frame needs %u bytes, more than two slots hold (%u usable each)");
    // F becomes f: newlib has no F; only infinities and NaNs would print in capitals.
    CHECK(rewritten("%F %.2F %10.1F", kVitaLengths) == "%f %.2f %10.1f");
}

TEST_CASE("printf C99: everything newlib reads is copied as it is, and a format with nothing to rewrite is not copied") {
    for (const char* format : {"", "plain text", "%d %u %x %s %c %p %f %e %g %%", "%llu %lld %llx %lu %ld", "%hu %hhu %hd",
                               "%Lf %5.2f %-3s %08X", "100%% sure: %%zu stays text", "%"}) {
        const C99Rewrite result = rewrite_c99_format(format, nullptr, 0, kVitaLengths);
        CHECK_MESSAGE(!result.changed, format);
        CHECK(rewritten(format, kVitaLengths) == format);
        const C99Format pass(format, kVitaLengths);
        CHECK(pass.c_str() == format);   // the very pointer: nothing copied
    }
    CHECK(rewritten("%%zu and %zu", kVitaLengths) == "%%zu and %u");
}

TEST_CASE("printf C99: a buffer too small gets a terminated prefix, and the length says how large it must be") {
    char out[6] = {'x', 'x', 'x', 'x', 'x', 'x'};
    const C99Rewrite result = rewrite_c99_format("ab%zucd", out, sizeof out, kVitaLengths);
    CHECK(result.changed);
    CHECK(result.length == 6);   // "ab%ucd"
    CHECK(std::string(out) == "ab%uc");
    char none[1] = {'x'};
    rewrite_c99_format("%zu", none, sizeof none, kVitaLengths);
    CHECK(none[0] == '\0');
}

TEST_CASE("printf C99: a long format is rewritten on the heap, a short one inline") {
    std::string long_format(C99Format::kInlineBytes + 40, 'a');
    long_format += " %zu";
    const C99Format heap(long_format.c_str(), kVitaLengths);
    REQUIRE(heap.c_str() != nullptr);
    CHECK_FALSE(heap.out_of_memory());
    CHECK(std::string(heap.c_str()) == std::string(C99Format::kInlineBytes + 40, 'a') + " %u");
    const C99Format inline_format("n=%zu", kVitaLengths);
    CHECK(std::string(inline_format.c_str()) == "n=%u");
    const C99Format null_format(nullptr, kVitaLengths);
    CHECK(null_format.c_str() == nullptr);
    CHECK_FALSE(null_format.out_of_memory());
}

TEST_CASE("printf C99: the rewrite prints what the original prints on this host's C99 printf") {
    // This host's own sizes (kTargetC99Lengths): the stand-in for the Vita, where the same rule picks "" and "ll".
    CHECK(kTargetC99Lengths.z == std::string(integer_length_for(sizeof(size_t))));
    prints_the_same("%zu bytes", size_t(5898240));
    prints_the_same("%zu", SIZE_MAX);
    prints_the_same("%zd", static_cast<std::ptrdiff_t>(-42));
    prints_the_same("%zx|%#zX|%08zo", size_t(0xBEEF), size_t(0xBEEF), size_t(511));
    prints_the_same("[%-8zu|%.3zu|%*zu]", size_t(12), size_t(7), 6, size_t(99));
    prints_the_same("%jd %ju", INTMAX_MIN, UINTMAX_MAX);
    prints_the_same("%td %tx", static_cast<std::ptrdiff_t>(-3), static_cast<std::ptrdiff_t>(255));
    prints_the_same("%F %.3F", 1.5, -0.125);
    // A conversion after the rewritten one reads its own argument (newlib, unrewritten, would read the size as a char*).
    prints_the_same("%s needs %zu bytes, %s holds %zu (%llu%%)", "frame", size_t(6266880), "a slot", size_t(2097136),
                    static_cast<unsigned long long>(299));
    prints_the_same("GXM frame slots: a frame needs %zu bytes, more than two slots hold (%zu usable each)",
                    size_t(5898240), size_t(2097136));
}

TEST_CASE("printf C99: F is printed as f, which differs only for infinities and NaNs") {
    const C99Format rewrite("%F", kVitaLengths);
    char out[16];
    std::snprintf(out, sizeof out, rewrite.c_str(), HUGE_VAL);
    CHECK(std::string(out) == "inf");
}
