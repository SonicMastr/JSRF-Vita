#include "combiner_keys.h"
namespace rhi::gxm {
bool operator==(const CombinerProgramKey& a, const CombinerProgramKey& b) {
    return a.entry == b.entry && a.blend == b.blend;
}
std::optional<unsigned> CombinerKeys::add(const CombinerProgramKey& key) {
    for (unsigned i = 0; i < size_; ++i)
        if (keys_[i] == key)
            return i;
    if (size_ == keys_.size())
        return {};
    keys_[size_] = key;
    return size_++;
}
} // namespace rhi::gxm
