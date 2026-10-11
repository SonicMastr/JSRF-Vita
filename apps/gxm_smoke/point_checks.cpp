#include "point_checks.h"
#include "gxm/diagnostic_support.h"
#include <psp2/kernel/clib.h>
#include <cmath>
#include <cstring>
#include <vector>

namespace {
using namespace rhi;
constexpr TextureId kTexture = 921000; // Separate from line and sampler fixtures.
DrawCall points(FrameList& frame, unsigned family, bool explicit_size, bool indexed) {
    DrawCall draw; draw.prim=Prim::PointList;
    draw.layout=family==3 ? gxm::diagnostic_combiner_layout(explicit_size) :
        family ? gxm::diagnostic_textured_layout(explicit_size) : gxm::diagnostic_layout(explicit_size);
    const float xs[]={20.5f,300.5f,320.5f,340.5f};
    const float sizes[]={11,1,3,7};
    std::vector<float> vertices(4*draw.layout.stride/4);
    for (unsigned i=0;i<4;++i) {
        auto* value=vertices.data()+i*draw.layout.stride/4;
        value[0]=2*xs[i]/640-1; value[1]=1-2*240.5f/480;
        value[2]=.25f; value[3]=1; value[5]=value[7]=1;
        if (family==2) value[8]=value[9]=.5f;
        if (family==3) for (unsigned stage=0;stage<4;++stage) value[15+stage*4]=1;
        if (explicit_size) value[draw.layout.stride/4-1]=sizes[i];
    }
    draw.vertices=frame.append(vertices.data(),vertices.size()*4);
    draw.first=1; draw.count=4; // Includes a repeated final point, excludes prefix.
    if (indexed) {
        const uint16_t indices[]={0,1,2,3,3}; draw.indices=frame.append(indices,sizeof indices);
    } else {
        // A generated draw has a duplicate final vertex instead of an index.
        draw.vertices=frame.allocate(5*draw.layout.stride);
        auto* to=frame.arena_bytes(draw.vertices);
        std::memcpy(to,vertices.data(),vertices.size()*4);
        std::memcpy(to+4*draw.layout.stride,vertices.data()+3*draw.layout.stride/4,draw.layout.stride);
    }
    if (family==2) {
        draw.textures[0].texture=kTexture;
        draw.program.stages[0].color_op=StageOp::Modulate;
        draw.program.stages[0].color_arg2=StageArg::Diffuse;
        draw.program.stages[0].alpha_op=StageOp::SelectArg1;
        draw.program.stages[0].alpha_arg1=StageArg::Diffuse;
    }
    if (family==3) {
        draw.program.combiners=true;
        draw.combiner.final_abcd=4; draw.combiner.final_efg=0x1400;
    }
    return draw;
}
bool pixel(GxmDiagnosticBackend& backend,unsigned x,unsigned y,unsigned green,unsigned alpha,std::string& err) {
    uint8_t value[4]{};
    if (!backend.read_pixel(x,y,value,err)) return false;
    if (value[0] || std::abs(int(value[1])-int(green))>2 || value[2] || std::abs(int(value[3])-int(alpha))>2) {
        err="GXM point pixel "+std::to_string(x)+","+std::to_string(y)+" expected "+
            std::to_string(green)+","+std::to_string(alpha)+" got "+
            std::to_string(value[0])+","+std::to_string(value[1])+","+
            std::to_string(value[2])+","+std::to_string(value[3]);
        return false;
    }
    return true;
}
}
bool point_checks(rhi::GxmDiagnosticBackend& backend,unsigned& frames,std::string& err) {
    using namespace rhi;
    frames=0;
    for (unsigned family=0;family<4;++family)
    for (bool explicit_size : {false,true})
    for (bool indexed : {false,true})
    for (unsigned state=0;state<9;++state) {
        FrameList frame; frame.begin_frame(frames+1);
        if (!frames) {
            frame.create_texture(kTexture,{TextureFormat::RGBA8,1,1,1});
            const uint8_t white[]={255,255,255,255}; frame.update_texture(kTexture,0,white,4);
        }
        ClearOp clear; clear.color=clear.depth=clear.stencil=true; clear.z=.5f; clear.s=0x55;
        frame.begin_pass({},clear);
        auto draw=points(frame,family,explicit_size,indexed);
        auto& pipeline=draw.pipeline;
        unsigned expected=255,alpha=255;
        if (state==1) pipeline.cull=CullMode::Front;
        if (state==2) pipeline.cull=CullMode::Back;
        if (state==3 || state==4) {
            pipeline.depth_enable=true; pipeline.depth_func=state==3 ? CompareFunc::Less : CompareFunc::Never;
            if (state==4) expected=0;
        }
        if (state==5 || state==6) {
            pipeline.stencil.enable=true; pipeline.stencil.ref=0x55;
            pipeline.stencil.func=state==5 ? CompareFunc::Equal : CompareFunc::Never;
            if (state==6) expected=0;
        }
        if (state==7) pipeline.color_write_mask=2;
        if (state==8) {
            pipeline.blend_enable=true; pipeline.src=pipeline.dst=BlendFactor::SrcAlpha;
            auto* raw=frame.arena_bytes(draw.vertices);
            for (unsigned i=0;i<draw.vertices.size/draw.layout.stride;++i) {
                const float half=.5f; std::memcpy(raw+i*draw.layout.stride+28,&half,4);
            }
            expected=128; alpha=191;
            // Avoid drawing the duplicate twice in this blend case.
            draw.count=3;
        }
        frame.draw(draw); frame.end_pass(); frame.present();
        if (!backend.execute(frame,err)) return false;
        std::memset(frame.arena_bytes({0,uint32_t(frame.arena().size())}),0xA5,frame.arena().size());
        frame.reset(); ++frames;
        if (!backend.poison_completed_geometry(err)) return false;
        for (unsigned i=0;i<3;++i) {
            const unsigned x=300+20*i,radius=explicit_size ? (i==2 ? 3 : i) : 0;
            if (!pixel(backend,x,240,expected,alpha,err) ||
                !pixel(backend,x+radius,240,expected,alpha,err) ||
                !pixel(backend,x+radius+1,240,0,255,err) ||
                !pixel(backend,x,240+radius+1,0,255,err)) {
                err+=" case "+std::to_string(frames); return false;
            }
        }
        if (!pixel(backend,20,240,0,255,err)) return false;
    }
    // Force slot rotation with expanded default points. Clear uses triangles;
    // the following line and point must each restore their own polygon mode.
    FrameList stress; stress.begin_frame(++frames);
    ClearOp clear; clear.color=true; stress.begin_pass({},clear);
    constexpr unsigned count=6800;
    std::vector<float> vertices(count*8);
    for (unsigned i=0;i<count;++i) {
        auto* value=vertices.data()+i*8;
        value[0]=2*300.5f/640-1; value[1]=1-2*240.5f/480;
        value[2]=.25f; value[3]=value[4]=value[7]=1;
    }
    DrawCall large; large.layout=gxm::diagnostic_layout(); large.prim=Prim::PointList; large.count=count;
    for (unsigned i=0;i<4;++i) { large.vertices=stress.append(vertices.data(),vertices.size()*4); stress.draw(large); }
    stress.clear(clear);
    auto line=points(stress,0,false,false); line.prim=Prim::LineList; line.count=2; stress.draw(line);
    stress.clear(clear);
    auto final=points(stress,0,true,true); stress.draw(final);
    stress.end_pass(); stress.present();
    if (!backend.execute(stress,err) || !backend.poison_completed_geometry(err) ||
        !pixel(backend,320,240,255,255,err) || !pixel(backend,310,240,0,255,err)) return false;
    FrameList cleanup; cleanup.begin_frame(++frames); cleanup.destroy_texture(kTexture);
    cleanup.begin_pass({},{}); cleanup.end_pass(); cleanup.present();
    if (!backend.execute(cleanup,err)) return false;
    sceClibPrintf("GXM points PASS: 144 solid/wide/texture/full indexed/generated default/variable raster/blend cases, flush/ordered clear/mode restore, %u frames\n",frames);
    return true;
}
