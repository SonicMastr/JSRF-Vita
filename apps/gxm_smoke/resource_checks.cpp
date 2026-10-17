#include "resource_checks.h"
#include "gxm/diagnostic_support.h"
#include "smoke_log.h"
#include <array>
#include <cmath>
#include <cstring>

namespace {
using namespace rhi;
using Color=std::array<uint8_t,4>;
constexpr TextureId kTexture=930000,kReplacement=kTexture+1;
constexpr Color kBlue{0,0,255,255},kGreen{0,255,0,255},kRed{255,0,0,255};
FrameList begin(unsigned frames) { FrameList frame; frame.begin_frame(10000+frames); return frame; }
bool pixels(SmokeRenderer& backend,const Color& expected,std::string& err) {
    uint8_t guest[4]{};
    if (!backend.read_pixel(320,240,guest,err)) return false;
    if (!backend.compares()) return true;   // collecting: nothing was drawn (smoke_renderer.h)
    for (unsigned i=0;i<4;++i) if (guest[i]!=expected[i]) {
        err="GXM resource pixel mismatch: back buffer "+std::to_string(guest[0])+","+
            std::to_string(guest[1])+","+std::to_string(guest[2])+","+std::to_string(guest[3])+
            " expected "+std::to_string(expected[0])+","+std::to_string(expected[1])+","+
            std::to_string(expected[2])+","+std::to_string(expected[3]);
        return false;
    }
    return true;
}
bool submit(SmokeRenderer& backend,FrameList& frame,unsigned& frames,std::string& err) {
    frame.present();
    if (!backend.execute(frame,err)) return false;
    if (!frame.arena().empty())
        std::memset(frame.arena_bytes({0,uint32_t(frame.arena().size())}),0xA5,frame.arena().size());
    frame.reset(); ++frames;
    return true;
}
void sample(FrameList& frame,TextureId id) {
    ClearOp clear; clear.color=true; frame.begin_pass({},clear);
    const float xy[][2]={{-1,-1},{1,-1},{-1,1},{1,1}};
    float vertices[4][12]{};
    for (unsigned i=0;i<4;++i) {
        auto* value=vertices[i]; value[0]=xy[i][0]; value[1]=xy[i][1]; value[2]=.5f;
        value[3]=value[4]=value[5]=value[6]=value[7]=1; value[8]=value[9]=.5f;
    }
    DrawCall draw; draw.layout=gxm::diagnostic_textured_layout(); draw.prim=Prim::TriangleStrip; draw.count=4;
    draw.vertices=frame.append(vertices,sizeof vertices); draw.textures[0].texture=id;
    draw.program.stages[0].color_op=draw.program.stages[0].alpha_op=StageOp::SelectArg1;
    frame.draw(draw); frame.end_pass();
}
void primitive(FrameList& frame,bool point) {
    ClearOp clear; clear.color=true; clear.rgba[0]=1; frame.begin_pass({},clear);
    float vertices[2][9]{};
    for (unsigned i=0;i<2;++i) {
        auto* value=vertices[i];
        const float x=point ? 320.5f : i ? 340.5f : 300.5f;
        value[0]=2*x/640-1; value[1]=1-2*240.5f/480; value[2]=.5f; value[3]=value[7]=1;
        value[point ? 5 : 6]=1; value[8]=7;
    }
    DrawCall draw; draw.layout=gxm::diagnostic_layout(point);
    draw.prim=point ? Prim::PointList : Prim::LineList; draw.count=point ? 1 : 2;
    if (point) draw.vertices=frame.append(vertices[0],36);
    else {
        float packed[2][8];
        for (unsigned i=0;i<2;++i) std::memcpy(packed[i],vertices[i],32);
        draw.vertices=frame.append(packed,sizeof packed);
    }
    frame.draw(draw); frame.end_pass();
}
}
bool resource_checks(SmokeRenderer& backend,unsigned& frames,std::string& err) {
    using namespace rhi;
    frames=0;
    auto empty=begin(frames);
    if (!submit(backend,empty,frames,err)) return false;
    Color previous{}; uint8_t baseline[4]{};
    if (!backend.read_pixel(320,240,baseline,err)) return false;
    std::memcpy(previous.data(),baseline,4);
    if (!pixels(backend,previous,err)) return false;
    auto create=begin(frames); create.create_texture(kTexture,{TextureFormat::RGBA8,1,1,1});
    auto blue=kBlue; create.update_texture(kTexture,0,blue.data(),blue.size()); blue.fill(0);
    if (!submit(backend,create,frames,err) || !pixels(backend,previous,err)) return false;
    auto first=begin(frames); sample(first,kTexture);
    if (!submit(backend,first,frames,err) || !pixels(backend,kBlue,err)) return false;
    auto dropped=begin(frames); dropped.update_texture(kTexture,0,kGreen.data(),4); dropped.present();
    auto absorbed=begin(frames); absorbed.absorb_resources(std::move(dropped));
    if (!submit(backend,absorbed,frames,err) || !pixels(backend,kBlue,err)) return false;
    auto second=begin(frames); sample(second,kTexture);
    if (!submit(backend,second,frames,err) || !pixels(backend,kGreen,err)) return false;
    auto bad=begin(frames); bad.create_texture(kReplacement,{TextureFormat::RGBA8,1,1,1});
    bad.update_texture(kTexture,1,kRed.data(),4); bad.present();
    if (backend.execute(bad,err) || err.empty()) {
        err="GXM invalid resource-only batch was accepted"; return false;
    }
    err.clear();
    auto replacement=begin(frames); replacement.create_texture(kReplacement,{TextureFormat::RGBA8,1,1,1});
    replacement.update_texture(kReplacement,0,kBlue.data(),4);
    if (!submit(backend,replacement,frames,err) || !pixels(backend,kGreen,err)) return false;
    auto destroy=begin(frames); destroy.destroy_texture(kTexture);
    if (!submit(backend,destroy,frames,err) || !pixels(backend,kGreen,err)) return false;
    auto third=begin(frames); sample(third,kReplacement);
    if (!submit(backend,third,frames,err) || !pixels(backend,kBlue,err)) return false;
    auto point=begin(frames); primitive(point,true);
    if (!submit(backend,point,frames,err) || !pixels(backend,kGreen,err)) return false;
    auto after_point=begin(frames);
    if (!submit(backend,after_point,frames,err) || !pixels(backend,kGreen,err)) return false;
    auto line=begin(frames); primitive(line,false);
    if (!submit(backend,line,frames,err) || !pixels(backend,kBlue,err)) return false;
    auto after_line=begin(frames);
    if (!submit(backend,after_line,frames,err) || !pixels(backend,kBlue,err)) return false;
    auto cleanup=begin(frames); cleanup.destroy_texture(kReplacement);
    if (!submit(backend,cleanup,frames,err) || !pixels(backend,kBlue,err)) return false;
    auto final=begin(frames);
    if (!submit(backend,final,frames,err) || !pixels(backend,kBlue,err)) return false;
    smoke_log("GXM resources PASS: %u submissions, empty/create/owned upload/absorbed update/destroy, atomic rejection/recovery, back buffer after points and lines\n",frames);
    return true;
}
