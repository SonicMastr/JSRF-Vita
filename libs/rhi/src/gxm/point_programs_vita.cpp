#include "point_programs_vita.h"
#include "gxm_diagnostic_shaders.h"

namespace rhi::gxm {
bool PointPrograms::initialize(SceGxmShaderPatcher* patcher, std::string& err) {
    patcher_=patcher;
    const unsigned char* binaries[] = {generated::kGxmDiagnosticPointVertex,
        generated::kGxmTexturePointVertex,generated::kGxmCombinerPointVertex};
    const SceGxmProgram* definitions[3]{};
    for (unsigned family=0;family<3;++family) {
        definitions[family]=reinterpret_cast<const SceGxmProgram*>(binaries[family]);
        if (!check(sceGxmProgramCheck(definitions[family]),"check point vertex binary",err) ||
            !check(sceGxmShaderPatcherRegisterProgram(patcher_,definitions[family],&ids_[family]),
                   "register point vertex",err)) return false;
    }
    const char* full_names[] = {"position","color","secondary","uv0","uv1","uv2","uv3"};
    const char* simple_names[] = {"position","color","uv"};
    // Two solid layouts, two texture UV selections, four full UV selections.
    // Wide solid retains unused UV bytes; PSIZE stays at the source tail.
    const unsigned families[] = {0,0,1,1,2,2,2,2};
    const uint16_t strides[] = {36,52,52,52,116,116,116,116};
    for (unsigned variant=0;variant<vertices_.size();++variant) {
        const unsigned family=families[variant], count=family==2 ? 7 : family==1 ? 3 : 2;
        const auto* definition=definitions[family];
        SceGxmVertexAttribute attributes[8]{};
        for (unsigned i=0;i<=count;++i) {
            const bool point=i==count;
            const char* name=point ? "point_size" : (family==2 ? full_names[i] : simple_names[i]);
            const auto* parameter=sceGxmProgramFindParameterByName(definition,name);
            if (!parameter || sceGxmProgramParameterGetCategory(parameter)!=SCE_GXM_PARAMETER_CATEGORY_ATTRIBUTE ||
                sceGxmProgramParameterGetComponentCount(parameter)!=4) {
                err="GXM point attribute reflection mismatch: family "+std::to_string(family)+" "+name+
                    " components "+(parameter ? std::to_string(sceGxmProgramParameterGetComponentCount(parameter)) : "missing");
                return false;
            }
            attributes[i].streamIndex=0; attributes[i].offset=point ? strides[variant]-4 : i*16;
            if (!point && family==2 && (i==3 || i==4)) {
                const unsigned bit=i==3 ? 1 : 2;
                attributes[i].offset=((variant-4)&bit) ? 64 : 48;
            }
            if (!point && variant==3 && i==2) {
                // Compact textured vertices omit UV1. The immutable zero
                // stream supplies its xy default without duplicating vertices.
                attributes[i].streamIndex=1; attributes[i].offset=0;
            }
            // GXM's runtime unpacker supplies a float4 attribute register
            // even for scalar Cg inputs (SDK graphics guide, offline vertex
            // unpacking). Only the raw PSIZE scalar is fetched from memory.
            attributes[i].format=SCE_GXM_ATTRIBUTE_FORMAT_F32; attributes[i].componentCount=point ? 1 : 4;
            attributes[i].regIndex=uint16_t(sceGxmProgramParameterGetResourceIndex(parameter));
        }
        const SceGxmVertexStream streams[]={{strides[variant],SCE_GXM_INDEX_SOURCE_INDEX_16BIT},
                                          {0,SCE_GXM_INDEX_SOURCE_INDEX_16BIT}};
        if (!check(sceGxmShaderPatcherCreateVertexProgram(patcher_,ids_[family],attributes,count+1,streams,2,
                   &vertices_[variant]),"patch point vertex",err)) return false;
    }
    return true;
}
SceGxmVertexProgram* PointPrograms::vertex(const DrawCall& draw) const {
    if (full_fragment(draw)) return vertices_[4+diagnostic_uv_variant(draw)];
    if (program_reads_texture(draw.program,0)) return vertices_[2+(diagnostic_uv_variant(draw)&1)];
    return vertices_[(draw.layout.stride==48 || draw.layout.stride==52) ? 1 : 0];
}
void PointPrograms::reset() {
    if (patcher_) {
        for (auto& vertex : vertices_) if (vertex) {
            (void)sceGxmShaderPatcherReleaseVertexProgram(patcher_,vertex); vertex=nullptr;
        }
        for (auto& id : ids_) if (id) {
            (void)sceGxmShaderPatcherUnregisterProgram(patcher_,id); id=nullptr;
        }
    }
    patcher_=nullptr;
}
} // namespace rhi::gxm
