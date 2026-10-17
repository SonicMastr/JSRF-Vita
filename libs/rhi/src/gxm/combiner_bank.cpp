#include "combiner_bank.h"
#include "gles2/combiner_source.h"

namespace rhi::gxm {
GxmCombinerKey combiner_key(const DrawCall& draw) { return gles2::make_combiner_key(draw).words; }
const GxmCombinerBankEntry* match_combiner_bank(GxmCombinerBank bank, const DrawCall& draw) {
    if (!draw.program.combiners || !bank.entries)
        return nullptr;
    const auto key = combiner_key(draw);
    for (size_t i = 0; i < bank.count; ++i) {
        const auto& entry = bank.entries[i];
        if (entry.gxp && entry.gxp_bytes && entry.key == key)
            return &entry;
    }
    return nullptr;
}
bool build_combiner_cg(const GxmCombinerKey& key, std::string& source, std::string& reason) {
    return gles2::build_combiner_source({key}, source, reason, gles2::CombinerDialect::LegacyCg);
}
} // namespace rhi::gxm
