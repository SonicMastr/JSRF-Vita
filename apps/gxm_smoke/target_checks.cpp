#include "target_checks.h"
#include "gxm/diagnostic_support.h"
#include <psp2/kernel/clib.h>
#include <array>
#include <cstdio>

namespace {
using namespace rhi;
constexpr TextureId kA=500000, kB=kA+1, kDepth=kA+2, kNewDepth=kA+3, kChain=kA+4;
using Color = std::array<uint8_t,4>;
constexpr Color kRed{255,0,0,255}, kGreen{0,255,0,255}, kBlue{0,0,255,255}, kYellow{255,255,0,255};
ClearOp black() { ClearOp op; op.color=true; return op; }
Viewport area(unsigned width=17,unsigned height=13) { return {0,0,float(width),float(height),0,1}; }
FrameList begin(unsigned frames) { FrameList f; f.begin_frame(9000+frames); return f; }
void color(FrameList& f, const Color& rgba, float z=.25f, const PipelineState& pipeline={},
           const Viewport& viewport=area(), float left=-1,float right=1,float bottom=-1,float top=1) {
    const float xy[4][2]={{left,bottom},{right,bottom},{left,top},{right,top}};
    float values[4][8]{};
    for(unsigned i=0;i<4;++i) {
        values[i][0]=xy[i][0]; values[i][1]=xy[i][1]; values[i][2]=z; values[i][3]=1;
        for(unsigned c=0;c<4;++c) values[i][4+c]=float(rgba[c])/255;
    }
    DrawCall draw; draw.layout=gxm::diagnostic_layout(); draw.viewport=viewport; draw.pipeline=pipeline;
    draw.prim=Prim::TriangleStrip; draw.count=4; draw.vertices=f.append(values,sizeof values); f.draw(draw);
}
void sample(FrameList& f, TextureId id, const Viewport& viewport={}, float left=-1,float right=1) {
    const float xy[4][2]={{left,-1},{right,-1},{left,1},{right,1}};
    float values[4][12]{};
    for(unsigned i=0;i<4;++i) {
        values[i][0]=xy[i][0]; values[i][1]=xy[i][1]; values[i][2]=.5f; values[i][3]=1;
        for(unsigned c=0;c<4;++c) values[i][4+c]=1;
        values[i][8]=float(i&1); values[i][9]=1-float(i>>1); values[i][11]=1;
    }
    DrawCall draw; draw.layout=gxm::diagnostic_textured_layout(); draw.viewport=viewport;
    draw.prim=Prim::TriangleStrip; draw.count=4; draw.vertices=f.append(values,sizeof values);
    auto& stage=draw.program.stages[0]; stage.color_op=stage.alpha_op=StageOp::SelectArg1;
    draw.textures[0].texture=id; auto& sampler=draw.textures[0].sampler;
    sampler.min=sampler.mag=Filter::Point; sampler.u=sampler.v=AddressMode::Clamp; f.draw(draw);
}
bool submit(GxmDiagnosticBackend& backend, FrameList& f, unsigned& frames, std::string& err, bool poison=true) {
    f.present(); if(!backend.execute(f,err)) return false;
    f.reset(); ++frames;
    return !poison || backend.poison_completed_geometry(err);
}
bool pixel(GxmDiagnosticBackend& backend,unsigned x,unsigned y,const Color& expected,std::string& err) {
    uint8_t actual[4]{}; if(!backend.read_pixel(x,y,actual,err)) return false;
    for(unsigned c=0;c<4;++c) if(actual[c]!=expected[c]) {
        char message[160]; std::snprintf(message,sizeof message,"GXM target pixel (%u,%u) lane %u: %u vs %u",x,y,c,actual[c],expected[c]);
        err=message; return false;
    }
    return true;
}
void back(FrameList& f, TextureId id) { f.begin_pass({},black()); sample(f,id); f.end_pass(); }
PipelineState history(uint8_t stencil) {
    PipelineState state; state.depth_enable=true; state.depth_write=false; state.depth_func=CompareFunc::Equal;
    state.stencil.enable=true; state.stencil.func=CompareFunc::Equal; state.stencil.ref=stencil; return state;
}
} // namespace

bool target_checks(rhi::GxmDiagnosticBackend& backend,unsigned& frames,std::string& err) {
    using namespace rhi;
    const auto before=backend.texture_statistics();
    {
        auto f=begin(frames);
        for(auto id:{kA,kB}) f.create_texture(id,{TextureFormat::RGBA8,17,13,1,TextureUsage::ColorTarget});
        f.create_texture(kDepth,{TextureFormat::D24S8,17,13,1,TextureUsage::DepthTarget});
        f.create_texture(kChain,{TextureFormat::RGBA8,9,7,1,TextureUsage::ColorTarget});
        auto clear=black(); clear.depth=clear.stencil=true; clear.z=.5f; clear.s=0x55;
        f.begin_pass({kA,kDepth},clear);
        PipelineState seed; seed.depth_enable=true; seed.depth_func=CompareFunc::Always;
        seed.stencil.enable=true; seed.stencil.ref=0xA5; seed.stencil.pass=StencilOp::Replace;
        color(f,kRed,.25f,seed,area(),-1,0,0,1); color(f,kGreen,.25f,seed,area(),0,1,0,1);
        color(f,kBlue,.25f,seed,area(),-1,0,-1,0); color(f,kYellow,.25f,seed,area(),0,1,-1,0); f.end_pass();
        f.begin_pass({kChain,0},{}); sample(f,kA,area(9,7)); f.end_pass();
        f.begin_pass({kB,kDepth},{}); color(f,kGreen,.25f,history(0xA5)); f.end_pass();
        f.begin_pass({},black()); sample(f,kChain,{},-1,0); sample(f,kB,{},0,1); f.end_pass();
        if(!submit(backend,f,frames,err) || !pixel(backend,80,120,kRed,err) || !pixel(backend,240,120,kGreen,err) ||
           !pixel(backend,80,360,kBlue,err) || !pixel(backend,240,360,kYellow,err) || !pixel(backend,480,240,kGreen,err)) return false;
    }
    // Empty/no-depth work must preserve both the existing color and the
    // independent depth attachment, including after presentation.
    {
        auto f=begin(frames); f.begin_pass({kA,kDepth},{}); f.end_pass(); back(f,kA);
        if(!submit(backend,f,frames,err) || !pixel(backend,160,120,kRed,err) || !pixel(backend,480,360,kYellow,err)) return false;
        f=begin(frames); f.begin_pass({kA,kDepth},{}); color(f,kGreen,.25f,history(0xA5)); f.end_pass(); back(f,kA);
        if(!submit(backend,f,frames,err) || !pixel(backend,320,240,kGreen,err)) return false;
    }
    {
        auto f=begin(frames); ClearOp depth; depth.depth=true; depth.z=.75f;
        f.begin_pass({kA,kDepth},depth); f.end_pass(); back(f,kA);
        if(!submit(backend,f,frames,err) || !pixel(backend,320,240,kGreen,err)) return false;
        f=begin(frames); f.begin_pass({kB,kDepth},black()); color(f,kBlue,.75f,history(0xA5)); f.end_pass(); back(f,kB);
        if(!submit(backend,f,frames,err) || !pixel(backend,320,240,kBlue,err)) return false;
        f=begin(frames); ClearOp stencil; stencil.stencil=true; stencil.s=0x5A;
        f.begin_pass({kA,kDepth},stencil); f.end_pass();
        f.begin_pass({kB,kDepth},{}); color(f,kYellow,.75f,history(0x5A)); f.end_pass(); back(f,kB);
        if(!submit(backend,f,frames,err) || !pixel(backend,320,240,kYellow,err)) return false;
    }
    {
        auto f=begin(frames); f.create_texture(kNewDepth,{TextureFormat::D24S8,17,13,1,TextureUsage::DepthTarget});
        f.begin_pass({kA,kNewDepth},{}); f.end_pass(); back(f,kA);
        if(!submit(backend,f,frames,err) || !pixel(backend,320,240,kGreen,err)) return false;
        f=begin(frames); f.begin_pass({kA,kNewDepth},{}); color(f,kRed,1,history(0)); f.end_pass(); back(f,kA);
        if(!submit(backend,f,frames,err) || !pixel(backend,320,240,kRed,err)) return false;
        f=begin(frames); auto clear=black(); clear.depth=clear.stencil=true; clear.z=.8f; clear.s=0x11;
        f.begin_pass({kA,0},clear); PipelineState absent; absent.depth_enable=absent.stencil.enable=true;
        absent.depth_func=absent.stencil.func=CompareFunc::Never; color(f,kBlue,.5f,absent); f.end_pass(); back(f,kA);
        if(!submit(backend,f,frames,err) || !pixel(backend,320,240,kBlue,err)) return false;
        f=begin(frames); f.begin_pass({kA,kDepth},{}); color(f,kGreen,.75f,history(0x5A)); f.end_pass(); back(f,kA);
        for(auto id:{kA,kB,kDepth,kNewDepth,kChain}) f.destroy_texture(id);
        if(!submit(backend,f,frames,err) || !pixel(backend,320,240,kGreen,err)) return false;
    }
    // SDK viewport/region clip: a transform larger than the attachment stays
    // unchanged; the color surface clips its stores. Resizing this viewport
    // would expose the blue right half in the 17-pixel target.
    {
        constexpr TextureId clipped=500050;
        auto f=begin(frames); f.create_texture(clipped,{TextureFormat::RGBA8,17,13,1,TextureUsage::ColorTarget});
        f.begin_pass({clipped,0},black());
        color(f,kRed,.25f,{},area(34,26),-1,0);
        color(f,kBlue,.25f,{},area(34,26),0,1); f.end_pass(); back(f,clipped);
        if(!submit(backend,f,frames,err) || !pixel(backend,80,240,kRed,err) ||
           !pixel(backend,600,240,kRed,err)) return false;
        f=begin(frames); f.begin_pass({clipped,0},black());
        auto offset=area(34,26); offset.x=2; offset.y=1;
        color(f,kRed,.25f,{},offset,-1,0); color(f,kBlue,.25f,{},offset,0,1);
        f.end_pass(); back(f,clipped); f.destroy_texture(clipped);
        if(!submit(backend,f,frames,err) || !pixel(backend,40,240,{0,0,0,255},err) ||
           !pixel(backend,160,240,kRed,err) || !pixel(backend,600,240,kRed,err)) return false;
    }
    // The real queue's dropped-frame resource merge must retain target draws.
    {
        auto dropped=begin(frames); dropped.create_texture(500100,{TextureFormat::RGBA8,17,13,1,TextureUsage::ColorTarget});
        dropped.begin_pass({500100,0},{}); color(dropped,kBlue); dropped.end_pass(); dropped.present();
        auto next=begin(frames); back(next,500100); next.destroy_texture(500100);
        next.absorb_resources(std::move(dropped));
        if(!submit(backend,next,frames,err) || !pixel(backend,320,240,kBlue,err)) return false;
    }
    // Queue targets without intermediate readback/finish. Recycled addresses
    // must not expose stale texture data or free images still used by fragments.
    for(unsigned i=0;i<32;++i) {
        auto f=begin(frames); const TextureId id=500200+i;
        f.create_texture(id,{TextureFormat::RGBA8,17,13,1,TextureUsage::ColorTarget});
        f.begin_pass({id,0},{}); color(f,(i&1)?kBlue:kRed); f.end_pass(); back(f,id); f.destroy_texture(id);
        if(!submit(backend,f,frames,err,false)) return false;
    }
    if(!backend.poison_completed_geometry(err) || !pixel(backend,320,240,kBlue,err)) return false;
    {
        const auto make=[&](unsigned count) {
            auto f=begin(frames);
            for(unsigned i=0;i<count;++i) {
                const TextureId id=501000+i; f.create_texture(id,{TextureFormat::RGBA8,7,5,1,TextureUsage::ColorTarget});
                auto clear=black(); clear.rgba[1]=1; f.begin_pass({id,0},clear); f.end_pass();
            }
            back(f,501000+count-1); for(unsigned i=0;i<count;++i) f.destroy_texture(501000+i); f.present(); return f;
        };
        auto rejected=make(33);
        if(backend.execute(rejected,err) || err.find("native color target object budget")==std::string::npos) {
            err="GXM target object pressure did not reject atomically"; return false;
        }
        err.clear(); auto accepted=make(32);
        if(!backend.execute(accepted,err)) return false;
        accepted.reset(); ++frames;
        if(!backend.poison_completed_geometry(err) || !pixel(backend,320,240,kGreen,err)) return false;
    }
    const auto after=backend.texture_statistics();
    if(after.uploaded_bytes!=before.uploaded_bytes || after.initialized_bytes!=before.initialized_bytes ||
       after.copied_images!=before.copied_images) { err="GXM target passes added CPU image traffic"; return false; }
    sceClibPrintf("GXM targets PASS: %u frames, NPOT chain/orientation, shared depth/history, independent clears, absent depth, dropped/queued targets and 32-object recovery; zero CPU image traffic\n",frames);
    return true;
}
