#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace rhi {
// GPU-only recording owns values without maintaining numeric admission state.
// Explicit reference diagnostics can inspect these bytes on demand.
class VertexConstantRegisters {
public:
    using Values = float[192][4];
    const Values& values() const { return values_; }
    const float* operator[](size_t row) const { return values_[row]; }
    bool all_supported() const {
        for (const auto& row : values_) if (!row_supported(row)) return false;
        return true;
    }
    bool supported(size_t row) const {
        return row < 192 && row_supported(values_[row]);
    }
    static bool row_supported(const void* values) {
        const auto* bytes = static_cast<const unsigned char*>(values);
        for(size_t lane=0;lane<4;++lane) {
            uint32_t bits;
            std::memcpy(&bits,bytes+lane*4,4);
            bits &= 0x7FFFFFFFu;
            // Exact preliminary binding envelope, M16-D3/native_vertices.cpp.
            // Integer classification cannot flush a subnormal or evaluate sNaN.
            if((bits != 0 && bits < 0x00800000u) || bits > 0x5E800000u) return false;
        }
        return true;
    }
    bool write(size_t first,const void* source,size_t count) {
        if(first > 192 || count > 192-first || (!source && count)) return false;
        if(!count) return true;
        // A caller may pass this bank's const read view as an overlapping source.
        std::memmove(values_[first],source,count*16);
        return true;
    }
    void clear() {
        std::memset(values_,0,sizeof values_);
    }
private:
    Values values_{};
};
} // namespace rhi
