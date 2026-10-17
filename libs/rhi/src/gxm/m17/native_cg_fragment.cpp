#include "gxm/m17/native_cg_fragment.h"

#include "gxm/m17/uniform_plan.h"

namespace rhi::gxm::m17 {
namespace {
// CombinerKey::words[41] is the alpha comparison (gles2/combiner_source.cpp, kAlpha; uniform_plan.cpp repeats it).
constexpr size_t kAlphaWord = 41;

std::string fail(std::string* reason, const std::string& why) {
    if (reason) *reason = why;
    return {};
}
}  // namespace

std::string build_native_cg_fragment(const FragmentProgramKey& key, std::string* reason) {
    if (reason) reason->clear();
    if (key.family != Family::Combiner) return fail(reason, "not a combiner key (the stage family has its own dialect)");
    // The GLSL direct-read fields belong to the GLES2 dialect; the bank's equivalents are `reads`. A key that sets
    // them would compare unequal to the derived key of the same program.
    if (key.combiner.lod_free != 0 || key.combiner.unit_q != 0)
        return fail(reason, "the combiner key carries GLSL direct-read bits; the Cg dialect takes its reads from the program key");
    if (uint32_t(key.certified_alpha) != key.combiner.words[kAlphaWord])
        return fail(reason, "a combiner program emits the draw's own alpha compare (the opaque-alpha certificate covers stages only)");

    gles2::NativeCgInterface interface_;
    for (size_t stage = 0; stage < key.reads.size(); ++stage) {
        const StageReadBits& bits = key.reads[stage];
        interface_.reads[stage].shader_bias = bits.bias == BiasForm::ShaderBias;
        interface_.reads[stage].unit_q = bits.unit_q;
        interface_.reads[stage].fold_u = bits.fold_u;
        interface_.reads[stage].fold_v = bits.fold_v;
    }
    for (const FieldRef& field : fragment_layout(key))
        interface_.fields.push_back(gles2::NativeCgField{field_name(field), field.offset, field.size});

    std::string source, why;
    if (!gles2::build_native_cg_combiner(key.combiner, interface_, source, why)) return fail(reason, why);
    return source;
}

}  // namespace rhi::gxm::m17
