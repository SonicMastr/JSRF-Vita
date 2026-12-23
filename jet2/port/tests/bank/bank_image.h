// Hand-made bank images for the tests, laid out as gxm/bank.h documents. The programs are a GXP header and filler.
#pragma once

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <tuple>
#include <vector>

#include "bank.h"

namespace bank_image {

struct Program {
    uint64_t hash = 0;
    uint8_t stage = 0, variant = 0;
    uint16_t mask = 0;
    uint16_t buffer_bytes = 0;
    uint8_t samplers = 0, cubes = 0, flags = 0;
    std::vector<uint8_t> attributes;   // the n of each ATTRn the program kept; offsets and registers are derived
    uint8_t tag = 0;                   // a byte of its GXP, to tell programs apart
    uint16_t outputs = jet2::gxm::kAllOutputs;   // format 2's outputs word; format 1 has the stride in its place
};

inline void put(std::vector<uint8_t>& out, uint64_t value, int bytes) {
    for (int i = 0; i < bytes; ++i) out.push_back(static_cast<uint8_t>(value >> (8 * i)));
}

// The fallbacks every bank must have.
inline std::vector<Program> fallbacks() {
    std::vector<Program> programs;
    for (uint8_t number = 0; number < 8; ++number) {
        Program program;
        program.hash = number;
        program.variant = 2;
        program.mask = jet2::gxm::fallback_vertex_mask(number);
        program.buffer_bytes = 384;
        for (uint8_t n = 0; n < 16; ++n)
            if (program.mask >> n & 1) program.attributes.push_back(n);
        program.tag = number;
        programs.push_back(program);
    }
    Program pixel;
    pixel.hash = 8;
    pixel.stage = 1;
    pixel.variant = 2;
    pixel.buffer_bytes = 336;
    pixel.samplers = 1;
    pixel.flags = 1;
    pixel.tag = 8;
    programs.push_back(pixel);
    pixel.hash = 9;   // the quads' one, without discard
    pixel.flags = 0;
    pixel.tag = 9;
    programs.push_back(pixel);
    return programs;
}

// A bank file in memory, 16-byte aligned like the block the device reads it into. Format 2 is what build_bank.py writes;
// format 1 is the banks without outputs words, which the device still reads.
class Image {
public:
    explicit Image(std::vector<Program> programs, bool with_fallbacks = true, uint32_t format = 2) {
        if (with_fallbacks)
            for (const Program& fallback : fallbacks()) programs.push_back(fallback);
        std::sort(programs.begin(), programs.end(), [](const Program& a, const Program& b) {
            return std::tie(a.hash, a.stage, a.variant, a.mask, a.outputs) <
                   std::tie(b.hash, b.stage, b.variant, b.mask, b.outputs);
        });

        const uint32_t count = static_cast<uint32_t>(programs.size());
        const uint32_t reflection_offset = 64 + 32 * count;
        std::vector<uint8_t> reflection;
        std::vector<uint32_t> runs;
        for (const Program& program : programs) {
            runs.push_back(reflection_offset + static_cast<uint32_t>(reflection.size()));
            uint8_t reg = 0;
            for (uint8_t n : program.attributes) {
                put(reflection, n, 1);
                put(reflection, reg, 1);
                put(reflection, jet2::gxm::attribute_offset(program.mask, n), 2);
                reg = static_cast<uint8_t>(reg + 4);
            }
        }
        const uint32_t programs_offset = (reflection_offset + static_cast<uint32_t>(reflection.size()) + 15) & ~15u;
        constexpr uint32_t kProgramBytes = 0x50;
        const uint32_t size = programs_offset + kProgramBytes * count;

        std::vector<uint8_t> file;
        for (char c : {'J', 'E', 'T', '2', 'G', 'X', 'M', 'B'}) file.push_back(static_cast<uint8_t>(c));
        put(file, format, 4);
        put(file, size, 4);
        put(file, count, 4);
        put(file, 64, 4);
        put(file, reflection_offset, 4);
        put(file, reflection.size(), 4);
        file.resize(64, 0);
        for (uint32_t i = 0; i < count; ++i) {
            const Program& program = programs[i];
            put(file, program.hash, 8);
            put(file, program.stage, 1);
            put(file, program.variant, 1);
            put(file, program.mask, 2);
            put(file, programs_offset + kProgramBytes * i, 4);
            put(file, kProgramBytes, 4);
            put(file, runs[i], 4);
            put(file, program.buffer_bytes, 2);
            put(file, program.samplers, 1);
            put(file, program.cubes, 1);
            put(file, program.attributes.size(), 1);
            put(file, program.flags, 1);
            put(file, format == 1 ? jet2::gxm::vertex_stride(program.mask) : program.outputs, 2);
        }
        file.insert(file.end(), reflection.begin(), reflection.end());
        file.resize(programs_offset, 0);
        for (const Program& program : programs) {
            std::vector<uint8_t> gxp = {'G', 'X', 'P', 0, 1, 4, 0, 0};
            put(gxp, kProgramBytes, 4);
            gxp.resize(kProgramBytes, 0);
            gxp[0x20] = program.tag;
            file.insert(file.end(), gxp.begin(), gxp.end());
        }

        storage_.resize(file.size() + 16);
        data_ = storage_.data() + (16 - reinterpret_cast<uintptr_t>(storage_.data()) % 16) % 16;
        std::memcpy(data_, file.data(), file.size());
        size_ = file.size();
    }
    Image(const Image&) = delete;

    uint8_t* data() { return data_; }
    size_t size() const { return size_; }
    // The offset of entry `index` of the table, for tests that damage it.
    static size_t entry(uint32_t index) { return 64 + 32 * size_t{index}; }

private:
    std::vector<uint8_t> storage_;
    uint8_t* data_ = nullptr;
    size_t size_ = 0;
};

}  // namespace bank_image
