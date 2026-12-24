// Runs host/textures.cpp's Unswizzle and Convert, from the user's Jet2 clone, beside jet2/port/gxm/xbox_texels.cpp on
// textures made by chance: every pixel of every level of every format it takes must be the same. run.sh builds this when
// the clone is there; extract_convert.py takes the functions out of the clone into a folder outside the repository.
#include <stdio.h>

#include <random>
#include <vector>

#include "xbox_texels.h"

void jet2_convert_level(unsigned format, const uint8_t * src, unsigned width, unsigned height, unsigned bytes,
                        uint32_t * out);

int main() {
    std::mt19937 rng(20261223);
    unsigned levels = 0, failures = 0;
    for (unsigned format = 0x02; format <= 0x07; ++format)
        for (unsigned width = 1; width <= 512; width *= 2)
            for (unsigned height = 1; height <= 512; height *= 2) {
                const unsigned bytes = format >= 0x06 ? 4 : 2;
                if (!jet2gxm::xbox_swizzled_convertible(format, width, height)) {
                    printf("format %02x %ux%u is refused\n", format, width, height);
                    return 1;
                }
                std::vector<uint8_t> src(size_t(width) * height * bytes);
                for (uint8_t & b : src) b = uint8_t(rng());
                // filled differently: a pixel left unwritten by either does not pass
                std::vector<uint32_t> jet2(size_t(width) * height, 0x11111111u), ours(jet2.size(), 0x22222222u);
                jet2_convert_level(format, src.data(), width, height, bytes, jet2.data());
                jet2gxm::convert_xbox_swizzled(format, src.data(), width, height, ours.data());
                ++levels;
                if (jet2 != ours && failures++ < 10) {
                    size_t i = 0;
                    while (jet2[i] == ours[i]) ++i;
                    printf("format %02x %ux%u: pixel %zu,%zu is %08x, Jet2 makes %08x\n", format, width, height,
                           i % width, i / width, unsigned(ours[i]), unsigned(jet2[i]));
                }
            }
    // what is left to Jet2's own conversion
    for (const unsigned format : {0x00u, 0x01u, 0x0Bu, 0x0Cu, 0x19u, 0x1Au, 0x24u, 0x3Au})
        if (jet2gxm::xbox_swizzled_convertible(format, 64, 64)) failures++, printf("format %02x is taken\n", format);
    if (jet2gxm::xbox_swizzled_convertible(0x06, 48, 64) || jet2gxm::xbox_swizzled_convertible(0x06, 64, 0))
        failures++, printf("a size that is not a power of two is taken\n");
    if (failures) {
        printf("FAILED: %u of %u levels differ from Jet2's conversion\n", failures, levels);
        return 1;
    }
    printf("texel conversion: %u levels equal Jet2's Unswizzle and Convert\n", levels);
    return 0;
}
