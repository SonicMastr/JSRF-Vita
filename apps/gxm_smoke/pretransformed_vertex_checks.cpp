#include "pretransformed_vertex_checks.h"
#include "gxm/diagnostic_support.h"
#include <xshader/combiner.h>
#include <psp2/kernel/clib.h>
#include <array>
#include <cmath>
#include <cstring>
#include <vector>

namespace {
using namespace rhi;
using Color=std::array<uint8_t,4>;
constexpr TextureId kTexture=950000;
constexpr Color kPixels[]={{255,0,0,255},{0,255,0,255},{0,0,255,255},{255,255,0,255}};
bool pixel(GxmDiagnosticBackend& backend,unsigned x,unsigned y,const Color& expected,std::string& err) {
    uint8_t actual[4]{};
    if (!backend.read_pixel(x,y,actual,err)) return false;
    for (unsigned i=0;i<4;++i) if (std::abs(int(actual[i])-int(expected[i]))>2) {
        err="GXM pretransformed UV pixel "+std::to_string(x)+","+std::to_string(y)+
            " channel "+std::to_string(i)+" expected "+std::to_string(expected[i])+
            " got "+std::to_string(actual[i]); return false;
    }
    return true;
}
DrawCall vertices(FrameList& frame,bool full,bool points) {
    DrawCall draw;
    draw.layout=full ? gxm::diagnostic_combiner_layout(points) : gxm::diagnostic_textured_layout(points);
    draw.prim=points ? Prim::PointList : Prim::TriangleStrip; draw.count=points ? 1 : 4;
    std::vector<float> bytes(draw.count*draw.layout.stride/4);
    const float xy[][2]={{-1,-1},{1,-1},{-1,1},{1,1}};
    const float uv[][2]={{.25f,.25f},{.75f,.75f},{.75f,.25f},{.25f,.75f}};
    for (unsigned v=0;v<draw.count;++v) {
        auto* value=bytes.data()+v*draw.layout.stride/4;
        value[0]=points ? 2*320.5f/640-1 : xy[v][0];
        value[1]=points ? 1-2*240.5f/480 : xy[v][1];
        value[2]=.5f; value[3]=1;
        for (unsigned i=4;i<8;++i) value[i]=1;
        if (full) for (unsigned stage=0;stage<4;++stage) {
            value[12+4*stage]=uv[stage][0]; value[13+4*stage]=uv[stage][1]; value[15+4*stage]=1;
        } else { value[8]=value[9]=.75f; value[11]=1; }
        if (points) value[draw.layout.stride/4-1]=7;
    }
    draw.vertices=frame.append(bytes.data(),bytes.size()*4);
    // PreTransformed consumes final positions/colors. Poisoning the entire
    // inactive fixed block catches accidentally running lighting or matrices.
    draw.program.lighting=true; draw.program.tex_matrix[0]=draw.program.tex_matrix[1]=true;
    std::memset(&draw.vertex_uniforms,0xFF,sizeof draw.vertex_uniforms);
    return draw;
}
}

bool pretransformed_vertex_checks(rhi::GxmDiagnosticBackend& backend,unsigned& frames,std::string& err) {
    using namespace rhi;
    frames=0;
    auto initial=backend.texture_statistics();
    FrameList resources; resources.begin_frame(30000);
    resources.create_texture(kTexture,{TextureFormat::RGBA8,2,2,1});
    resources.update_texture(kTexture,0,kPixels,sizeof kPixels);
    resources.present();
    if (!backend.execute(resources,err)) return false;
    ++frames;
    for (bool points : {false,true})
        for (auto first : {TexSource::UV0,TexSource::UV1,TexSource::CameraSpaceNormal})
            for (auto second : {TexSource::UV0,TexSource::UV1})
                for (unsigned test=0;test<5;++test) {
                    FrameList frame; frame.begin_frame(30000+frames);
                    ClearOp clear; clear.color=true; frame.begin_pass({},clear);
                    const bool full=test!=0;
                    auto draw=vertices(frame,full,points);
                    draw.program.tex_source[0]=first; draw.program.tex_source[1]=second;
                    const unsigned stage=full ? test-1 : 0;
                    draw.textures[stage].texture=kTexture;
                    draw.textures[stage].sampler.min=draw.textures[stage].sampler.mag=Filter::Point;
                    Color expected{};
                    if (full) {
                        namespace cb=xshader::combiner;
                        // M5 final combiner: inverted ZERO is one; A*B+C*(1-A)+D
                        // selects this texture directly, including its alpha.
                        const uint32_t source=cb::kT0+stage;
                        draw.program.combiners=true; draw.program.combiner_textures=uint8_t(1u<<stage);
                        draw.combiner.texture_modes[stage]=cb::kModeProject2D;
                        draw.combiner.final_abcd=(0x20u<<24)|(source<<16);
                        draw.combiner.final_efg=(source|16u)<<8;
                        const unsigned texel=stage==0 ? (first==TexSource::UV1 ? 3 : 0) :
                            stage==1 ? (second==TexSource::UV1 ? 3 : 0) : stage==2 ? 1 : 2;
                        expected=kPixels[texel];
                    } else {
                        draw.program.stages[0].color_op=StageOp::SelectArg1;
                        draw.program.stages[0].alpha_op=StageOp::SelectArg1;
                        // Compact UV1 is absent: default xy=(0,0), not UV0.
                        expected=kPixels[first==TexSource::UV1 ? 0 : 3];
                    }
                    frame.draw(draw); frame.end_pass(); frame.present();
                    if (!backend.execute(frame,err)) return false;
                    std::memset(frame.arena_bytes({0,uint32_t(frame.arena().size())}),0xA5,frame.arena().size());
                    frame.reset(); ++frames;
                    if (!backend.poison_completed_geometry(err) || !pixel(backend,320,240,expected,err) ||
                        (points && !pixel(backend,330,240,{0,0,0,255},err))) return false;
                }
    FrameList release; release.begin_frame(30000+frames); release.destroy_texture(kTexture);
    release.present();
    if (!backend.execute(release,err)) return false;
    ++frames;
    auto final=backend.texture_statistics();
    if (final.resident_images!=initial.resident_images || final.uploaded_bytes-initial.uploaded_bytes!=sizeof kPixels) {
        err="GXM pretransformed UV checks changed texture residency or repeated uploads"; return false;
    }
    sceClibPrintf("GXM pretransformed vertices PASS: %u submissions, 60 UV0/UV1/normal-selector pixels, compact missing UV1, four full stages, points, poisoned fixed uniforms\n",frames);
    return true;
}
