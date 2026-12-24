// The state whose calls only store in the device layer, as the game thread last recorded it (spec M33). A call that says
// what is already said changes nothing there, so it is left out of the ring: the device thread is spared it too.
//
// What the device layer does on these four calls (Jet2 host/device.cpp):
//   SetTexture       s_textures[stage] = texture
//   SetStreamSource  s_streams[stream] = {buffer, stride}
//   SetIndices       D3D__IndexData = indices->Data, s_baseVertex = base
//   SetTransform     s_transforms[state] = matrix, only where the words differ; the projection also counts its writes,
//                    and widens the game's view volume, so it is never left out
//   SetVertexShader  s_vertexHandle = handle, the program's own constants into the registers, and for the fixed pipeline
//                    its default colours into the vertex data: a repeat does nothing unless a program has constants
//                    (entry_points.cpp) or SetVertexData wrote in between (vertex_data_written)
// The game calls SetTransform for every range of every mesh (CBufferEntryList::DrawEntryRange's setTransform(6, -1)),
// and the buffers and indices with each range too.
//
// The only other writer of that state is the device layer itself, in code that runs on the game thread only in waiting
// and split entries (D3DResource_Release empties the stage of a texture it frees; CreateDevice and Reset set the
// transforms): those forget everything here (engine.cpp, wait_counted_as). Game thread only.
#pragma once

#include <stdint.h>
#include <string.h>

#include "sizes.h"

namespace jet2::calls {

constexpr uint32_t kProjectionState = 1;   // TS_PROJECTION (Jet2 host/xd3d.h, checked in sizes_check.cpp)

namespace detail {
// One word as a plain load: clang otherwise gathers neighbouring words into NEON registers, whose results cost the
// Cortex-A9 a stall to read.
__attribute__((always_inline)) inline uint32_t scalar_word(const uint8_t* at) {
    uint32_t word;
    memcpy(&word, at, sizeof word);
    asm("" : "+r"(word));
    return word;
}
}  // namespace detail

// Two matrices word for word, as the device layer's GxmSet compares them (JET2_M38_TRANSFORM), inline, where
// same_matrix() was a call: the game's repeats are two calls in three, and each is all sixteen words. Plain loads, a
// row at a time, so that matrices that differ (most in their first row) leave early. Either pointer need only be aligned
// to a word.
__attribute__((always_inline)) inline bool same_matrix_words(const void* a, const void* b) {
    const uint8_t* p = static_cast<const uint8_t*>(a);
    const uint8_t* q = static_cast<const uint8_t*>(b);
    for (uint32_t at = 0; at < kMatrixBytes; at += 16) {
        uint32_t differ = 0;
        for (uint32_t i = 0; i < 16; i += 4) differ |= detail::scalar_word(p + at + i) ^ detail::scalar_word(q + at + i);
        if (differ) return false;
    }
    return true;
}

class RecordedState {
public:
    // Each answers true when the call can be left out. Otherwise what it says is remembered, and the caller records it.
    bool texture(uint32_t stage, const void* texture) {
        if (stage >= kStages) return false;
        if ((textures_known_ & 1u << stage) && textures_[stage] == texture) return true;
        textures_known_ |= 1u << stage;
        textures_[stage] = texture;
        return false;
    }
    // `data` is the buffer's memory above stream 0, where the game thread marks it as read by reference (buffers.h),
    // and 0 at stream 0, whose draws look it up themselves: the header is not read for them.
    bool stream(uint32_t stream, const void* buffer, uint32_t data, uint32_t stride) {
        if (stream >= kStreams) return false;
        Stream& at = streams_[stream];
        if ((streams_known_ & 1u << stream) && at.buffer == buffer && at.data == data && at.stride == stride)
            return true;
        streams_known_ |= 1u << stream;
        at = {buffer, data, stride};
        return false;
    }
    // `data` is the index buffer's memory, which the device layer reads from the header when it plays the call.
    bool indices(const void* indices, uint32_t data, uint32_t base) {
        if (indices_known_ && indices_ == indices && index_data_ == data && base_vertex_ == base) return true;
        indices_known_ = true;
        indices_ = indices;
        index_data_ = data;
        base_vertex_ = base;
        return false;
    }
    // `kept` is the game thread's copy of the transform (spec M30-D5), which the caller writes when this answers false.
    // `words` compares with same_matrix_words() (JET2_M38_TRANSFORM).
    __attribute__((always_inline)) bool transform(uint32_t state, const void* matrix, const void* kept,
                                                  bool words = false) {
        if (state >= kTransforms || state == kProjectionState) return false;
        if ((transforms_known_ & 1u << state) && (words ? same_matrix_words(matrix, kept) : same_matrix(matrix, kept)))
            return true;
        transforms_known_ |= 1u << state;
        return false;
    }
    bool vertex_shader(uint32_t handle) {
        if (vertex_shader_known_ && vertex_shader_ == handle) return true;
        vertex_shader_known_ = true;
        vertex_shader_ = handle;
        return false;
    }
    void vertex_data_written() { vertex_shader_known_ = false; }
    // Nothing is known any more: the next call of each kind is recorded.
    void forget() {
        vertex_shader_known_ = false;
        textures_known_ = 0;
        streams_known_ = 0;
        indices_known_ = false;
        transforms_known_ = 0;
    }

private:
    static constexpr uint32_t kStages = 4, kStreams = 16;   // Jet2's arrays

    // Word for word, as the device layer's GxmSet compares them. Matrices that differ mostly differ in their first
    // words, and the loop stops there.
    static bool same_matrix(const void* a, const void* b) {
        const uint8_t* p = static_cast<const uint8_t*>(a);
        const uint8_t* q = static_cast<const uint8_t*>(b);
        for (uint32_t at = 0; at < kMatrixBytes; at += 8) {
            uint32_t x[2], y[2];
            memcpy(x, p + at, 8);
            memcpy(y, q + at, 8);
            if ((x[0] ^ y[0]) | (x[1] ^ y[1])) return false;
        }
        return true;
    }

    struct Stream {
        const void* buffer;
        uint32_t data, stride;
    };
    uint32_t textures_known_ = 0, streams_known_ = 0, transforms_known_ = 0;
    bool indices_known_ = false;
    const void* textures_[kStages] = {};
    const void* indices_ = nullptr;
    uint32_t index_data_ = 0, base_vertex_ = 0;
    Stream streams_[kStreams] = {};
    uint32_t vertex_shader_ = 0;
    bool vertex_shader_known_ = false;
};

}  // namespace jet2::calls
