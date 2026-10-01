#include "loader/loader.h"

#include <algorithm>
#include <cstring>

#include "symbols/csv.h"

namespace host::loader {

bool map_sections(const xbe::Image& img, VaSpan dest, std::string& err) {
    for (const xbe::Section& s : img.sections) {
        uint8_t* p = dest.ptr(s.virtual_address, s.virtual_size);
        if (!p) {
            err = "section " + s.name + " (" + symbols::hex8(s.virtual_address) + " + " + symbols::hex8(s.virtual_size) +
                  ") is outside the reserved range";
            return false;
        }
        // raw_size can differ from virtual_size: copy what the file has, zero the rest (.bss-style tails).
        const uint32_t n = std::min(s.raw_size, s.virtual_size);
        std::memcpy(p, img.file.data() + s.raw_address, n);
        std::memset(p + n, 0, s.virtual_size - n);
    }
    return true;
}

}  // namespace host::loader
