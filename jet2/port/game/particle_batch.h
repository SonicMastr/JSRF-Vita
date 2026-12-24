// jet2/port/game: one draw for a particle system (spec M52 step 1).
//
// The game draws a particle of kind 3 as a mesh of its own: its matrix into c[11..14], its alpha into c[1], one draw.
// Here the particles of a system go out in one draw of the game's own vertex program: particle k's matrix lies in
// palette slot k (c[11 + 4k]), its corners carry k as their bone, and the colour the program took from the constant
// c[1] comes with each vertex in v5. Positions, depth, fog and texture coordinates are computed by the same
// instructions from the same numbers, and the colour is the same four floats.
//
// Plain C++, no header of the game's or of Jet2's: tests/game/test_particle_batch.cpp runs it on a PC, and
// particle_batch_game.h joins it to the game.
#pragma once

#include <stdint.h>
#include <string.h>

namespace jet2::particle {

constexpr unsigned kMatrixSlots = 21;   // c[11]..c[94]: four registers a matrix, and c[95] is the last
constexpr unsigned kCorners = 6;        // the mesh's two triangles, as a list
constexpr unsigned kColourBytes = 16;   // four floats, as the constant held

// The NV2A vertex program `program` (the header word, then four words an instruction) with the one instruction that
// writes oD0 from c[1] made to read v5 instead. False, and nothing to use in `out`, when the program is not of that
// shape. The fields are xemu's, as libs/xshader of the main repository decodes them.
inline bool colour_from_vertex(const uint32_t* program, uint32_t* out, unsigned capacity) {
    if ((program[0] & 0xFFFF) != 0x2078) return false;
    const unsigned length = program[0] >> 16;
    if (1 + 4 * length > capacity) return false;
    memcpy(out, program, (1 + 4 * length) * 4);
    unsigned writers = 0;
    for (unsigned i = 0; i < length; i++) {
        uint32_t* d = out + 1 + 4 * i;
        const bool to_output = ((d[3] >> 12) & 15) != 0 && ((d[3] >> 11) & 1) != 0;
        if (!to_output || ((d[3] >> 3) & 15) != 3) continue;   // 3 is oD0
        const uint32_t ilu = (d[1] >> 25) & 7, mac = (d[1] >> 21) & 15, constant = (d[1] >> 13) & 255;
        const uint32_t a_mux = (d[2] >> 26) & 3, c_mux = (d[3] >> 28) & 3;
        const bool from_ilu = ((d[3] >> 2) & 1) != 0, relative = ((d[3] >> 1) & 1) != 0;
        // the ILU's MOV of c[1] (register + 96), alone or beside a MAC that reads only its A, and not a vertex input:
        // the instruction has one input number, which v5 takes
        const bool mac_leaves_v = mac == 0 || ((mac == 1 || mac == 13) && a_mux != 2);
        if (++writers > 1 || !from_ilu || ilu != 1 || c_mux != 3 || constant != 1 + 96 || relative || !mac_leaves_v)
            return false;
        d[1] = (d[1] & ~(15u << 9)) | 5u << 9;
        d[3] = (d[3] & ~(3u << 28)) | 2u << 28;
    }
    return writers == 1;
}

// A mesh's vertex, of the two formats the particle programs take, and the declaration of the batch's: the same
// registers (MUSASHI's WriteVertexDeclaration numbers them from v0) and the colour after them as FLOAT4 in v5.
struct Format {
    uint32_t layout;       // the game's FVF (g_progressLayouts)
    uint32_t stride;       // the mesh's
    uint32_t index_at;     // the offset of the bone indices, PBYTE4
    uint32_t index_count;  // how many of its bytes the program reads
    uint32_t attributes;   // the registers the declaration fills
    uint32_t declaration[8];
};

inline const Format* format_of(uint32_t layout) {
    static const Format formats[] = {
        // position, weight, two bone indices, normal, texture coordinates
        {0x1118, 40, 16, 2, 0x3F,
         {0x20000000, 0x40320000, 0x40120001, 0x40440002, 0x40320003, 0x40220004, 0x40420005, 0xFFFFFFFF}},
        // position, one bone index, normal, texture coordinates
        {0x1116, 36, 12, 1, 0x2F,
         {0x20000000, 0x40320000, 0x40440001, 0x40320002, 0x40220003, 0x40420005, 0xFFFFFFFF, 0}},
    };
    for (const Format& format : formats)
        if (format.layout == layout) return &format;
    return nullptr;
}

// The vertices of a batch: the mesh's six corners once, then a copy of them a particle.
class Quads {
public:
    // The mesh of the system, `indices` its two triangles, and the material's colour. False when a corner is not on
    // bone 0, the one matrix a particle has.
    bool begin(const Format& format, const uint8_t* vertices, const uint16_t* indices, float r, float g, float b) {
        format_ = &format;
        stride_ = format.stride + kColourBytes;
        count_ = 0;
        const float colour[4] = {r, g, b, 0};
        for (unsigned c = 0; c < kCorners; c++) {
            const uint8_t* source = vertices + size_t{indices[c]} * format.stride;
            for (unsigned i = 0; i < format.index_count; i++)
                if (source[format.index_at + i] != 0) return false;
            memcpy(corners_ + c * stride_, source, format.stride);
            memcpy(corners_ + c * stride_ + format.stride, colour, kColourBytes);
        }
        return true;
    }

    // One particle, in the next slot; the caller puts its matrix there. Not when full().
    void add(float alpha) {
        uint8_t* out = data_ + count_ * kCorners * stride_;
        memcpy(out, corners_, kCorners * stride_);
        for (unsigned c = 0; c < kCorners; c++, out += stride_) {
            for (unsigned i = 0; i < format_->index_count; i++) out[format_->index_at + i] = static_cast<uint8_t>(count_);
            memcpy(out + format_->stride + 12, &alpha, 4);
        }
        count_++;
    }

    void clear() { count_ = 0; }
    unsigned count() const { return count_; }
    bool full() const { return count_ == kMatrixSlots; }
    unsigned vertex_count() const { return count_ * kCorners; }
    unsigned stride() const { return stride_; }
    const uint8_t* data() const { return data_; }

private:
    static constexpr unsigned kStrideMost = 40 + kColourBytes;
    const Format* format_ = nullptr;
    unsigned stride_ = 0, count_ = 0;
    alignas(16) uint8_t corners_[kCorners * kStrideMost];
    alignas(16) uint8_t data_[kMatrixSlots * kCorners * kStrideMost];
};

}  // namespace jet2::particle
