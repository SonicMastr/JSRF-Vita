#include "stage_cg.h"

#include "uniform_plan.h"

namespace rhi::gxm::m17 {

bool build_native_cg_stage(const FragmentProgramKey& key, std::string& source, std::string& reason) {
    source.clear();
    reason.clear();
    if (key.family != Family::Stage) { reason = "not a stage-family key"; return false; }
    // fragment_layout and build_stage_source both read the compare from the stage key; certified_alpha is the same
    // fact stated for the bank key (program_keys.h), so a disagreement is a key the deriver did not write.
    if (uint8_t(key.certified_alpha) != key.stage.values.back()) {
        reason = "certified_alpha differs from the stage key's alpha compare";
        return false;
    }

    gles2::StageCgInputs cg;
    for (size_t stage = 0; stage < cg.reads.size(); ++stage) {
        const StageReadBits& bits = key.reads[stage];
        cg.reads[stage].shader_bias = bits.bias == BiasForm::ShaderBias;
        cg.reads[stage].fold_u = bits.fold_u;
        cg.reads[stage].fold_v = bits.fold_v;
    }
    for (const FieldRef& field : fragment_layout(key)) cg.fields.push_back({field_name(field), field.offset, field.size});
    return gles2::build_stage_source(key.stage, source, reason, gles2::StageDialect::NativeCg, &cg);
}

std::string build_native_cg_stage(const FragmentProgramKey& key) {
    std::string source, reason;
    return build_native_cg_stage(key, source, reason) ? source : std::string();
}

}  // namespace rhi::gxm::m17
