#include "fixed_vertex_checks.h"
#include <psp2/kernel/clib.h>
#include <array>
#include <cmath>
#include <cstring>

namespace {
using namespace rhi;
using Color=std::array<uint8_t,4>;
constexpr TextureId kTexture=940000;
void identity(float* rows) { for (unsigned i=0;i<16;++i) rows[i]=i%5==0 ? 1.0f : 0.0f; }
FrameList begin(unsigned frames) { FrameList frame; frame.begin_frame(20000+frames); ClearOp clear; clear.color=true; frame.begin_pass({},clear); return frame; }
DrawCall quad(FrameList& frame,bool lit=false) {
    DrawCall draw; draw.program.vertex=VertexMode::FixedFunction; draw.program.lighting=lit;
    draw.layout.stride=128; draw.layout.count=8;
    for (unsigned i=0;i<8;++i) draw.layout.attributes[i]={AttribSlot(i),AttribType::Float4,uint16_t(16*i)};
    const float xy[][2]={{-1,-1},{1,-1},{-1,1},{1,1}};
    float vertices[4][32]{};
    for (unsigned i=0;i<4;++i) {
        auto* value=vertices[i]; value[0]=xy[i][0]; value[1]=xy[i][1]; value[2]=.5f; value[3]=7;
        value[4]=1; // Unnormalized normal reference: world_view later scales it to length two.
        value[9]=value[11]=1;
        value[12]=.2f; value[13]=.3f; value[14]=.4f; value[15]=.5f;
        for (unsigned stage=0;stage<4;++stage) {
            value[16+4*stage]=(stage&1) ? .75f : .25f;
            value[17+4*stage]=(stage&2) ? .75f : .25f;
            value[19+4*stage]=1;
        }
    }
    draw.vertices=frame.append(vertices,sizeof vertices); draw.prim=Prim::TriangleStrip; draw.count=4;
    identity(draw.vertex_uniforms.world_view_proj); identity(draw.vertex_uniforms.world_view);
    identity(draw.vertex_uniforms.tex_matrix[0]); identity(draw.vertex_uniforms.tex_matrix[1]);
    return draw;
}
bool pixel(GxmDiagnosticBackend& backend,unsigned x,unsigned y,const Color& expected,std::string& err) {
    uint8_t actual[4]{}; if (!backend.read_pixel(x,y,actual,err)) return false;
    for (unsigned i=0;i<4;++i) if (std::abs(int(actual[i])-int(expected[i]))>2) {
        err="GXM fixed vertex pixel "+std::to_string(x)+","+std::to_string(y)+" expected "+
            std::to_string(expected[0])+","+std::to_string(expected[1])+","+std::to_string(expected[2])+","+std::to_string(expected[3])+
            " got "+std::to_string(actual[0])+","+std::to_string(actual[1])+","+std::to_string(actual[2])+","+std::to_string(actual[3]);
        return false;
    }
    return true;
}
bool submit(GxmDiagnosticBackend& backend,FrameList& frame,DrawCall draw,unsigned& frames,const Color& expected,
            std::string& err,unsigned x=320,unsigned y=240,bool outside=false) {
    frame.draw(draw); frame.end_pass(); frame.present();
    if (!backend.execute(frame,err)) return false;
    std::memset(frame.arena_bytes({0,uint32_t(frame.arena().size())}),0xA5,frame.arena().size());
    frame.reset(); ++frames;
    return backend.poison_completed_geometry(err) && pixel(backend,x,y,expected,err) &&
        (!outside || pixel(backend,320,240,{0,0,0,255},err));
}
void texture(DrawCall& draw) {
    draw.textures[0].texture=kTexture; draw.textures[0].sampler.min=draw.textures[0].sampler.mag=Filter::Point;
    draw.program.stages[0].color_op=draw.program.stages[0].alpha_op=StageOp::SelectArg1;
}
}
bool fixed_vertex_checks(rhi::GxmDiagnosticBackend& backend,unsigned& frames,std::string& err) {
    using namespace rhi;
    frames=0; const auto initial=backend.texture_statistics();
    const auto initial_vertices=backend.vertex_statistics();
    // Deliberately nonsymmetric rows and W=2. Object W=7 must be ignored:
    // the small transformed quad centers at NDC(.25,.25), pixel(400,180).
    {
        auto frame=begin(frames); auto draw=quad(frame);
        auto* rows=draw.vertex_uniforms.world_view_proj; std::memset(rows,0,64);
        rows[0]=.25f; rows[1]=.125f; rows[4]=-.125f; rows[5]=.25f;
        rows[10]=1; rows[12]=rows[13]=rows[14]=.5f; rows[15]=2;
        if (!submit(backend,frame,draw,frames,{0,255,0,255},err,400,180,true)) return false;
    }
    for (bool full : {false,true}) {
        auto frame=begin(frames); auto draw=quad(frame,true);
        auto& uniforms=draw.vertex_uniforms; std::memset(uniforms.world_view,0,64); uniforms.world_view[1]=2;
        uniforms.light_direction[1]=-1;
        const float diffuse[]={.3f,.4f,.2f,0},material[]={.5f,.25f,.75f,.6f};
        const float emissive[]={.1f,.05f,.02f,0},ambient[]={.02f,.03f,.04f,0},light_ambient[]={.01f,.02f,.03f,0};
        std::memcpy(uniforms.light_diffuse,diffuse,16); std::memcpy(uniforms.material_diffuse,material,16);
        std::memcpy(uniforms.material_emissive,emissive,16); std::memcpy(uniforms.ambient,ambient,16);
        std::memcpy(uniforms.light_ambient,light_ambient,16);
        draw.program.combiners=full; draw.combiner.final_abcd=4; draw.combiner.final_efg=0x1400;
        // ndotl=2, not one: (.43,.30,.39,.60), independent analytic reference.
        if (!submit(backend,frame,draw,frames,{110,77,99,153},err)) return false;
    }
    {
        auto frame=begin(frames); auto draw=quad(frame,true);
        draw.vertex_uniforms.material_diffuse[3]=1.5f;
        draw.vertex_uniforms.material_emissive[0]=2; draw.vertex_uniforms.ambient[1]=-.5f;
        if (!submit(backend,frame,draw,frames,{255,0,0,255},err)) return false;
    }
    // Compact color fetches prove typed padding and BGRA conversion; omitted
    // normal/specular/UVs come from immutable defaults, not expanded vertices.
    for (unsigned format=0;format<6;++format) {
        auto frame=begin(frames); auto draw=quad(frame);
        draw.layout.stride=32; draw.layout.count=format==5 ? 1 : 2;
        draw.layout.attributes[0]={AttribSlot::Position,AttribType::Float3,0};
        draw.layout.attributes[1]={AttribSlot::Diffuse,format==4 ? AttribType::UByte4Norm : AttribType(format<4 ? format : 3),16};
        float vertices[4][8]={{-1,-1,.5f,0,.5f,.25f,.75f,.4f},{1,-1,.5f,0,.5f,.25f,.75f,.4f},
                            {-1,1,.5f,0,.5f,.25f,.75f,.4f},{1,1,.5f,0,.5f,.25f,.75f,.4f}};
        if (format==4) for (auto& vertex : vertices) {
            const uint8_t bgra[]={17,83,201,255}; std::memcpy(vertex+4,bgra,4);
        }
        draw.vertices=frame.append(vertices,sizeof vertices);
        const Color expected[]={Color{128,0,0,255},Color{128,64,0,255},Color{128,64,191,255},
                                Color{128,64,191,102},Color{201,83,17,255},Color{255,255,255,255}};
        if (!submit(backend,frame,draw,frames,expected[format],err)) return false;
    }
    {
        auto frame=begin(frames); auto draw=quad(frame);
        frame.create_texture(kTexture,{TextureFormat::RGBA8,2,2,1});
        uint8_t texels[]={255,0,0,255,0,255,0,255,0,0,255,255,255,255,255,255};
        frame.update_texture(kTexture,0,texels,sizeof texels); std::memset(texels,0,sizeof texels);
        texture(draw);
        if (!submit(backend,frame,draw,frames,{255,0,0,255},err)) return false;
    }
    for (unsigned test=0;test<5;++test) {
        auto frame=begin(frames); auto draw=quad(frame); texture(draw); Color expected{0,255,0,255};
        if (test==0) draw.program.tex_source[0]=TexSource::UV1;
        if (test==1) {
            draw.program.tex_matrix[0]=true; draw.vertex_uniforms.tex_matrix[0][8]=.5f;
            draw.vertex_uniforms.tex_matrix[0][13]=.5f; // Fourth row must not translate 2D UVs (W=0).
        }
        if (test==2 || test==3) {
            draw.program.tex_source[0]=TexSource::CameraSpaceNormal;
            std::memset(draw.vertex_uniforms.world_view,0,64);
            draw.vertex_uniforms.world_view[0]=.25f; draw.vertex_uniforms.world_view[1]=.75f;
            if (test==2) expected={0,0,255,255};
            else { draw.program.tex_matrix[0]=true; draw.vertex_uniforms.tex_matrix[0][12]=.5f; draw.vertex_uniforms.tex_matrix[0][13]=-.5f; }
        }
        if (test==4) { draw.program.tex_source[0]=TexSource::UV1; draw.textures[0].sampler.min=draw.textures[0].sampler.mag=Filter::Linear; }
        if (!submit(backend,frame,draw,frames,expected,err)) return false;
    }
    // Exact full-pair linkage includes secondary color and all four UV sets.
    for (unsigned test=0;test<5;++test) {
        auto frame=begin(frames); auto draw=quad(frame); draw.program.combiners=true;
        const unsigned reg=test==0 ? 5 : 7+test;
        draw.combiner.final_abcd=reg; draw.combiner.final_efg=(reg+16)<<8;
        const Color expected[]={Color{51,77,102,128},Color{255,0,0,255},Color{0,255,0,255},Color{0,0,255,255},Color{255,255,255,255}};
        if (test) {
            const unsigned stage=test-1; draw.program.combiner_textures=uint8_t(1u<<stage);
            draw.combiner.texture_modes[stage]=1; draw.textures[stage].texture=kTexture;
            draw.textures[stage].sampler.min=draw.textures[stage].sampler.mag=Filter::Point;
            if (stage==1) draw.program.tex_source[1]=TexSource::UV1;
            if (stage>=2) {
                draw.program.tex_matrix[0]=draw.program.tex_matrix[1]=true;
                draw.vertex_uniforms.tex_matrix[0][8]=draw.vertex_uniforms.tex_matrix[1][8]=.5f;
            }
        }
        if (!submit(backend,frame,draw,frames,expected[test],err)) return false;
    }
    // Missing UV0 is (0,0,0,1); missing specular is zero in the full path.
    for (bool secondary : {false,true}) {
        auto frame=begin(frames); auto draw=quad(frame); draw.layout.count=3;
        if (secondary) { draw.program.combiners=true; draw.combiner.final_abcd=5; draw.combiner.final_efg=0x1500; }
        else texture(draw);
        if (!submit(backend,frame,draw,frames,secondary ? Color{0,0,0,0} : Color{255,0,0,255},err)) return false;
    }
    {
        auto frame=begin(frames); auto draw=quad(frame); draw.program.combiners=true;
        draw.combiner.final_abcd=5; draw.combiner.final_efg=0x1500;
        draw.layout.attributes[3].type=AttribType::UByte4Norm;
        const uint8_t bgra[]={31,79,193,151};
        for (unsigned i=0;i<4;++i) std::memcpy(frame.arena_bytes(draw.vertices)+128*i+48,bgra,4);
        if (!submit(backend,frame,draw,frames,{193,79,31,151},err)) return false;
    }
    for (bool camera : {false,true}) {
        auto frame=begin(frames); auto draw=quad(frame); draw.program.combiners=true;
        draw.program.combiner_textures=2; draw.combiner.texture_modes[1]=1;
        draw.combiner.final_abcd=9; draw.combiner.final_efg=0x1900;
        draw.textures[1].texture=kTexture; draw.textures[1].sampler.min=draw.textures[1].sampler.mag=Filter::Point;
        draw.program.tex_matrix[1]=true;
        if (camera) {
            draw.program.tex_source[1]=TexSource::CameraSpaceNormal;
            std::memset(draw.vertex_uniforms.world_view,0,64);
            draw.vertex_uniforms.world_view[0]=.25f; draw.vertex_uniforms.world_view[1]=.75f;
            draw.vertex_uniforms.tex_matrix[1][12]=.5f; draw.vertex_uniforms.tex_matrix[1][13]=-.5f;
        } else draw.vertex_uniforms.tex_matrix[1][8]=.5f;
        if (!submit(backend,frame,draw,frames,{0,255,0,255},err)) return false;
    }
    for (unsigned primitive=0;primitive<3;++primitive) {
        auto frame=begin(frames); auto draw=quad(frame);
        float vertices[2][33]{};
        for (unsigned i=0;i<2;++i) {
            vertices[i][0]=primitive==2 ? (i ? .05f : -.05f) : 2*320.5f/640-1;
            vertices[i][1]=1-2*240.5f/480; vertices[i][2]=.5f; vertices[i][3]=7;
            vertices[i][9]=vertices[i][11]=1; vertices[i][32]=7;
        }
        draw.prim=primitive==2 ? Prim::LineList : Prim::PointList; draw.count=primitive==2 ? 2 : 1;
        if (primitive==1) {
            draw.layout.stride=132;
            // Explicit size deliberately is not the last attribute.
            draw.layout.attributes[3]={AttribSlot::PointSize,AttribType::Float1,128};
            draw.vertices=frame.append(vertices[0],132);
        } else {
            float packed[2][32]; for (unsigned i=0;i<2;++i) std::memcpy(packed[i],vertices[i],128);
            draw.vertices=frame.append(packed,draw.count*128);
        }
        if (!submit(backend,frame,draw,frames,{0,255,0,255},err)) return false;
        if (primitive<2 && !pixel(backend,primitive ? 324 : 321,240,{0,0,0,255},err)) return false;
        if (primitive==1) {
            if (!pixel(backend,322,240,{0,255,0,255},err)) return false;
            uint8_t displayed[4]{};
            if (!backend.read_display_pixel(480,272,displayed,err)) return false;
            if (displayed[0] || displayed[1]!=255 || displayed[2] || displayed[3]!=255) {
                err="GXM fixed point scan-out differs"; return false;
            }
        }
    }
    for (bool indexed : {false,true}) {
        auto frame=begin(frames); auto draw=quad(frame);
        const auto source=draw.vertices; draw.vertices=frame.allocate(5*128);
        auto* destination=frame.arena_bytes(draw.vertices);
        const auto* original=frame.arena().data()+source.offset;
        std::memcpy(destination,original,128); std::memcpy(destination+128,original,512);
        const float red[]={1,0,0,1}; std::memcpy(destination+32,red,16);
        draw.first=1;
        if (indexed) {
            // Prefix 99 is outside the active index range; source vertex zero
            // is red and excluded. Repeated endpoints retain strip order.
            const uint16_t indices[]={99,1,1,2,3,4,4}; draw.indices=frame.append(indices,sizeof indices); draw.count=6;
        }
        if (!submit(backend,frame,draw,frames,{0,255,0,255},err,500,100)) return false;
    }
    // Fill the shared 32-pair cache with distinct padded raw layouts. Existing
    // keys remain usable after an overflow frame that also creates a texture.
    unsigned padding=0;
    while (backend.vertex_statistics().programs<32) {
        auto frame=begin(frames); auto draw=quad(frame);
        const auto source=draw.vertices; draw.layout.stride=uint16_t(1024+16*padding++);
        draw.vertices=frame.allocate(4*draw.layout.stride);
        for (unsigned i=0;i<4;++i)
            std::memcpy(frame.arena_bytes(draw.vertices)+i*draw.layout.stride,frame.arena().data()+source.offset+128*i,128);
        if (!submit(backend,frame,draw,frames,{0,255,0,255},err)) return false;
    }
    {
        auto frame=begin(frames); auto draw=quad(frame); draw.layout.stride=512;
        draw.vertices=frame.allocate(4*512);
        frame.create_texture(kTexture+1,{TextureFormat::RGBA8,1,1,1});
        frame.draw(draw); frame.end_pass(); frame.present();
        const auto before=backend.texture_statistics(); const auto programs=backend.vertex_statistics().programs;
        const auto sources=backend.vertex_statistics().registered_sources;
        if (backend.execute(frame,err) || err.find("pair budget")==std::string::npos ||
            backend.vertex_statistics().programs!=programs || backend.vertex_statistics().registered_sources!=sources ||
            backend.texture_statistics().resident_images!=before.resident_images) {
            err="GXM fixed pair overflow mutated cache/resources or was accepted"; return false;
        }
        err.clear();
        auto recovery=begin(frames); auto valid=quad(recovery);
        recovery.create_texture(kTexture+1,{TextureFormat::RGBA8,1,1,1}); recovery.destroy_texture(kTexture+1);
        if (!submit(backend,recovery,valid,frames,{0,255,0,255},err)) return false;
    }
    FrameList cleanup; cleanup.begin_frame(20000+frames); cleanup.destroy_texture(kTexture); cleanup.present();
    if (!backend.execute(cleanup,err)) return false;
    ++frames;
    if (backend.texture_statistics().resident_images!=initial.resident_images) { err="GXM fixed texture cleanup differs"; return false; }
    const unsigned expected_sources=initial_vertices.registered_sources+(initial_vertices.fixed_gpu_draws ? 0 : 1);
    if (backend.vertex_statistics().registered_sources!=expected_sources) {
        err="GXM fixed pairs duplicate the same offline vertex registration: expected "+
            std::to_string(expected_sources)+" got "+std::to_string(backend.vertex_statistics().registered_sources);
        return false;
    }
    sceClibPrintf("GXM fixed vertices PASS: %u submissions, matrix/W, unnormalized lighting/clamps, typed/default colors, texgen/matrices, four UVs/full linkage, points/lines/indexing, 32-pair rejection/recovery\n",frames);
    return true;
}
