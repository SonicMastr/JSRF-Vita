#include "common/key_search.h"
#include "game/global.h"
#include "math/math.h"
#include <cstring>

namespace game {
namespace {

// FILD treats the dword as signed, then FADD supplies its unsigned correction
// (0x000B3E23..39). Keep the live guest constant, including modified values.
double key_number(uint32_t bits) {
    const int64_t signed_value = bits < 0x80000000u ? int64_t(bits) : int64_t(bits) - 4294967296ll;
    double result = static_cast<double>(signed_value);
    if (bits >= 0x80000000u) result += static_cast<double>(global<float>(0x001C4558));
    return result;
}

uint32_t read_key(xmem::GuestAddr entries, uint32_t index) {
    // SHL and effective-address addition wrap at 32 bits (0x000B3E1D..23).
    // A byte copy also accepts the original x86's unaligned table pointers.
    const xmem::GuestAddr address = entries + (index << 4);
    uint32_t key;
    std::memcpy(&key, xmem::host<uint8_t>(address), sizeof(key));
    return key;
}

uint32_t search(xmem::GuestAddr entries, float query, uint32_t first, uint32_t last) {
    const double requested = static_cast<double>(query);
    for (;;) {
        const double lower = key_number(read_key(entries, first));
        // TEST AH,0x41; JP rejects greater-than and unordered comparisons
        // (0x000B3E39..42). Equality passes. Do not rewrite as !(query < lower).
        if (!(lower <= requested)) return 0xFFFFFFFFu;

        // Only the upper key is stored to float before comparison (0x000B3E66).
        const float upper = static_cast<float>(key_number(read_key(entries, last)));
        if (!(requested <= static_cast<double>(upper))) return 0xFFFFFFFFu;

        const double following = key_number(read_key(entries, first + 1u));
        if (requested < following) return first;  // 0x000B3E9D..AE: strict comparison.
        if (requested >= static_cast<double>(upper)) return last;

        // 0x000B3EC9..FB: wrapped unsigned span, double multiply then add,
        // rounded to float once, then CVTSS2SI through the existing helper.
        const double span = key_number(last - first);
        const double scaled = span * static_cast<double>(global<float>(0x001C4550));
        const float midpoint_value = static_cast<float>(scaled + key_number(first));
        const uint32_t midpoint = static_cast<uint32_t>(math::round_float(midpoint_value));
        const uint32_t result = search(entries, query, first + 1u, midpoint);
        if (result != 0xFFFFFFFFu) return result;
        // The original second recursive call returns directly (0x000B3F24..2D).
        // Reuse this host frame while keeping the same left-before-right search.
        first = midpoint;
    }
}

}  // namespace

uint32_t find_key_interval(const uint8_t* entries, float query, uint32_t first, uint32_t last) {
    return search(xmem::guest(entries), query, first, last);
}

}  // namespace game
