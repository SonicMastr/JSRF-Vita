#include "target_checks.h"
#include "gxm/diagnostic_support.h"
#include "smoke_log.h"
#include <array>
#include <cstdio>

namespace {
using namespace rhi;
constexpr TextureId kA=500000, kB=kA+1, kDepth=kA+2;
using Color = std::array<uint8_t,4>;
constexpr Color kRed{255,0,0,255}, kGreen{0,255,0,255}, kBlue{0,0,255,255}, kYellow{255,255,0,255};
ClearOp black() { ClearOp op; op.color=true; return op; }
// Every target here is 640x480, the one size besides the display's that the render-target budget holds (M17-D3: a third
// size does not fit the 26 MiB of contiguous memory); the diagnostic's 17x13 and 9x7 targets are gone with it.
Viewport area(unsigned width=640,unsigned height=480) { return {0,0,float(width),float(height),0,1}; }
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
bool submit(SmokeRenderer& backend, FrameList& f, unsigned& frames, std::string& err) {
    f.present(); if(!backend.execute(f,err)) return false;
    f.reset(); ++frames;
    return true;
}
bool pixel(SmokeRenderer& backend,unsigned x,unsigned y,const Color& expected,std::string& err) {
    uint8_t actual[4]{}; if(!backend.read_pixel(x,y,actual,err)) return false;
    if(!backend.compares()) return true;   // collecting: nothing was drawn (smoke_renderer.h)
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

bool target_checks(SmokeRenderer& backend,unsigned& frames,std::string& err) {
    using namespace rhi;
    // Render to texture and sample it in place (M17-D7): four quadrants of different colours drawn into a 640x480 target
    // with no depth texture of its own (it draws on its size's scratch depth, M17-D4a), then the target shown on the back
    // buffer by a full-screen quad. An asymmetric image exposes a flipped pass.
    {
        auto f=begin(frames); f.create_texture(kA,{TextureFormat::RGBA8,640,480,1,TextureUsage::ColorTarget});
        f.begin_pass({kA,0},black());
        color(f,kRed,.25f,{},area(),-1,0,0,1); color(f,kGreen,.25f,{},area(),0,1,0,1);
        color(f,kBlue,.25f,{},area(),-1,0,-1,0); color(f,kYellow,.25f,{},area(),0,1,-1,0); f.end_pass();
        back(f,kA);
        if(!submit(backend,f,frames,err) || !pixel(backend,160,120,kRed,err) || !pixel(backend,480,120,kGreen,err) ||
           !pixel(backend,160,360,kBlue,err) || !pixel(backend,480,360,kYellow,err)) return false;
        // The target keeps its colour: a pass that draws nothing on it leaves what it held.
        f=begin(frames); f.begin_pass({kA,0},{}); f.end_pass(); back(f,kA);
        if(!submit(backend,f,frames,err) || !pixel(backend,160,120,kRed,err) || !pixel(backend,480,360,kYellow,err)) return false;
    }
    // A depth target shared by two colour targets keeps its depth and stencil between passes and frames (M17-D4a): the
    // second target's draw passes only where the first pass wrote depth .25 and stencil 0xA5.
    {
        auto f=begin(frames);
        f.create_texture(kB,{TextureFormat::RGBA8,640,480,1,TextureUsage::ColorTarget});
        f.create_texture(kDepth,{TextureFormat::D24S8,640,480,1,TextureUsage::DepthTarget});
        auto clear=black(); clear.depth=clear.stencil=true; clear.z=.5f; clear.s=0x55;
        f.begin_pass({kA,kDepth},clear);
        PipelineState seed; seed.depth_enable=true; seed.depth_func=CompareFunc::Always;
        seed.stencil.enable=true; seed.stencil.ref=0xA5; seed.stencil.pass=StencilOp::Replace;
        color(f,kRed,.25f,seed,area()); f.end_pass();
        f.begin_pass({kB,kDepth},{}); color(f,kGreen,.25f,history(0xA5)); f.end_pass(); back(f,kB);
        if(!submit(backend,f,frames,err) || !pixel(backend,320,240,kGreen,err)) return false;
        // The next frame uses the stored depth again, and a depth-only clear changes what the history test sees.
        f=begin(frames); ClearOp depth; depth.depth=true; depth.z=.75f;
        f.begin_pass({kA,kDepth},depth); f.end_pass();
        f.begin_pass({kB,kDepth},black()); color(f,kBlue,.75f,history(0xA5)); f.end_pass(); back(f,kB);
        if(!submit(backend,f,frames,err) || !pixel(backend,320,240,kBlue,err)) return false;
        f=begin(frames); ClearOp stencil; stencil.stencil=true; stencil.s=0x5A;
        f.begin_pass({kA,kDepth},stencil); f.end_pass();
        f.begin_pass({kB,kDepth},{}); color(f,kYellow,.75f,history(0x5A)); f.end_pass(); back(f,kB);
        if(!submit(backend,f,frames,err) || !pixel(backend,320,240,kYellow,err)) return false;
        f=begin(frames); back(f,kB); for(auto id:{kA,kB,kDepth}) f.destroy_texture(id);
        // kB was destroyed in the frame that samples it: destroys come after the frame's draws.
        if(!submit(backend,f,frames,err) || !pixel(backend,320,240,kYellow,err)) return false;
    }
    // The real queue's dropped-frame resource merge must retain target draws (spec M8-D3).
    {
        auto dropped=begin(frames); dropped.create_texture(500100,{TextureFormat::RGBA8,640,480,1,TextureUsage::ColorTarget});
        dropped.begin_pass({500100,0},{}); color(dropped,kBlue); dropped.end_pass(); dropped.present();
        auto next=begin(frames); back(next,500100); next.destroy_texture(500100);
        next.absorb_resources(std::move(dropped));
        if(!submit(backend,next,frames,err) || !pixel(backend,320,240,kBlue,err)) return false;
    }
    // Targets created, drawn, sampled and destroyed in successive frames with no read-back between: recycled memory must
    // not expose stale texels or be reused under a scene that still samples it (parked until its notification).
    for(unsigned i=0;i<32;++i) {
        auto f=begin(frames); const TextureId id=500200+i;
        f.create_texture(id,{TextureFormat::RGBA8,640,480,1,TextureUsage::ColorTarget});
        f.begin_pass({id,0},{}); color(f,(i&1)?kBlue:kRed); f.end_pass(); back(f,id); f.destroy_texture(id);
        if(!submit(backend,f,frames,err)) return false;
    }
    if(!pixel(backend,320,240,kBlue,err)) return false;
    smoke_log("GXM targets PASS: %u frames, 640x480 render-to-texture orientation, shared depth/history, independent clears, dropped/queued targets and recycling\n",frames);
    return true;
}
