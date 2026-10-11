#include "sampler_checks.h"
#include "combiner_cases.h"
#include "gxm/diagnostic_support.h"
#include <psp2/kernel/clib.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace {
using namespace rhi;
constexpr uint8_t colors[][4]={{255,0,0,255},{0,255,0,255},{0,0,255,255},{255,255,255,255}};
constexpr uint16_t endpoints[]={0xF800,0x07E0,0x001F,0xFFFF};
constexpr unsigned read_x[]={80,320,560};
// Stay away from nearest-texel boundaries at every tested mip dimension;
// native interpolation may perturb an analytically integral texel position.
constexpr float checker_u=.328125f,checker_v=.40625f;
// Pixel-aligned quarter/half/quarter regions have exactly representable clip
// edges. Fractional thirds perturb derivatives at exact half-LOD boundaries.
constexpr float left_edges[]={-1,-.5f,.5f}, right_edges[]={-.5f,.5f,1};
void block(uint8_t* bytes,TextureFormat format,unsigned color) {
    if(format==TextureFormat::BC2) { std::memset(bytes,255,8); bytes+=8; }
    const auto value=endpoints[color];
    bytes[0]=bytes[2]=uint8_t(value); bytes[1]=bytes[3]=uint8_t(value>>8);
    std::memset(bytes+4,0,4);
}
std::vector<uint8_t> solid(const TextureDesc& desc,unsigned mip,unsigned color) {
    std::vector<uint8_t> bytes(texture_level_size(desc,mip));
    if(desc.format==TextureFormat::RGBA8) {
        for(size_t at=0;at<bytes.size();at+=4) std::memcpy(bytes.data()+at,colors[color],4);
    } else {
        const unsigned size=desc.format==TextureFormat::BC1?8:16;
        for(size_t at=0;at<bytes.size();at+=size) block(bytes.data()+at,desc.format,color);
    }
    return bytes;
}
FrameList begin(unsigned frames) {
    FrameList result; result.begin_frame(50000+frames); result.begin_pass({},{}); return result;
}
DrawCall definition(unsigned path) {
    DrawCall draw;
    if(!path) {
        draw.layout=gxm::diagnostic_textured_layout();
        draw.program.stages[0].color_op=draw.program.stages[0].alpha_op=StageOp::SelectArg1;
    } else {
        auto test=gxm_smoke::base(); auto& cfg=test.config;
        cfg.texture_modes=xshader::combiner::kModeProject2D;
        cfg.rgb_inputs[0]=uint32_t(xshader::combiner::kT0)<<24 | 0x20u<<16;
        cfg.alpha_inputs[0]=uint32_t(xshader::combiner::kT0|16)<<24 | 0x30u<<16;
        cfg.input_texture=(1u<<16)|(2u<<20);
        cfg.final_c0={1,1,1,1}; cfg.final_c1={0,0,0,0};
        // Stage zero has no mux/per-stage constant dependence. These structural
        // flags force a generic-bank miss without changing the reference value.
        if(path==1) cfg.mux_msb=cfg.unique_c0=cfg.unique_c1=true;
        draw=gxm_smoke::combiner_draw(test); draw.layout=gxm::diagnostic_combiner_layout();
    }
    draw.prim=Prim::TriangleStrip; draw.count=4; return draw;
}
void draw(FrameList& frame,TextureId texture,const Sampler& sampler,unsigned path,
          float u=.5f,float v=.5f,float slope=0,float left=-1,float right=1,float projection_w=1) {
    auto call=definition(path); call.textures[0]={texture,sampler};
    const unsigned stride=call.layout.stride/4;
    std::vector<float> vertices(4*stride,0);
    // All references read y240. A pixel-aligned 30-row center strip preserves
    // the analytic X derivative and actual fragment paths while avoiding
    // shading 450 unused rows in every generic-combiner sampler test.
    const float xy[][2]={{left,-.0625f},{right,-.0625f},{left,.0625f},{right,.0625f}};
    for(unsigned vertex=0;vertex<4;++vertex) {
        auto* row=vertices.data()+vertex*stride;
        row[0]=xy[vertex][0]; row[1]=xy[vertex][1]; row[2]=.5f; row[3]=1;
        std::fill(row+4,row+8,1.0f);
        // Align UV at the center pixel while retaining an analytic per-pixel
        // derivative across each triangle and each differently sized region.
        const unsigned coordinate=path?12:8;
        row[coordinate]=u+((row[0]+1)*320-float(read_x[path])-.5f)*slope;
        row[coordinate+1]=v; row[coordinate+3]=projection_w;
    }
    call.vertices=frame.append(vertices.data(),vertices.size()*sizeof(float)); frame.draw(call);
}
bool execute(GxmDiagnosticBackend& backend,FrameList& frame,unsigned& frames,std::string& error) {
    frame.end_pass(); frame.present();
    if(!backend.execute(frame,error)) return false;
    frame.reset(); ++frames; return true;
}
bool pixel(GxmDiagnosticBackend& backend,unsigned x,const uint8_t* expected,std::string& error) {
    uint8_t actual[4]{};
    if(!backend.read_pixel(x,240,actual,error)) return false;
    for(unsigned lane=0;lane<4;++lane) if(std::abs(int(actual[lane])-int(expected[lane]))>2) {
        char message[160]; std::snprintf(message,sizeof(message),"GXM sampler pixel x %u lane %u: %u vs %u",x,lane,unsigned(actual[lane]),unsigned(expected[lane]));
        error=message; return false;
    }
    return true;
}
bool triplet(GxmDiagnosticBackend& backend,FrameList& frame,TextureId id,const Sampler& sampler,
             float u,float v,float slope,const uint8_t* expected,unsigned& frames,std::string& error,
             float projection_w=1) {
    const auto before=backend.combiner_statistics();
    for(unsigned path=0;path<3;++path) draw(frame,id,sampler,path,u,v,slope,left_edges[path],right_edges[path],projection_w);
    if(!execute(backend,frame,frames,error)) return false;
    const auto after=backend.combiner_statistics();
    if(after.specialized_draws!=before.specialized_draws+1 || after.generic_draws!=before.generic_draws+1) {
        error="GXM sampler did not exercise both generic and specialized fragments"; return false;
    }
    for(auto x:read_x) if(!pixel(backend,x,expected,error)) return false;
    return true;
}
struct LodCase { float lambda,bias; Filter min,mag,mip; bool mipmaps=true,zero_w=false; };
constexpr LodCase lod_cases[]={
    {-1,0,Filter::Point,Filter::Linear,Filter::Point},
    {-1,0,Filter::Linear,Filter::Point,Filter::Linear},
    {.49f,0,Filter::Point,Filter::Linear,Filter::Point},
    {.51f,0,Filter::Point,Filter::Linear,Filter::Point},
    {1.25f,.03125f,Filter::Linear,Filter::Linear,Filter::Linear},
    {1.25f,0,Filter::Point,Filter::Point,Filter::Point},
    // Half-level ties use power-of-two derivatives plus exact float bias;
    // irrational exp2(half) derivatives can land on either side after fetch.
    {1,.5f,Filter::Linear,Filter::Point,Filter::Point,true,true},
    {2,.5f,Filter::Point,Filter::Point,Filter::Point,true,true},
    {5.75f,0,Filter::Linear,Filter::Linear,Filter::Linear},
    {1,0,Filter::Linear,Filter::Linear,Filter::Linear,false},
    {1.25f,0,Filter::Point,Filter::Point,Filter::Linear},
    // Use an exactly representable derivative for this exact half-level tie.
    // exp2(1.25) rounded in the vertex data can put lambda just above 0.5.
    {1,-.5f,Filter::Linear,Filter::Linear,Filter::Point,true,true}};
void lod_reference(const LodCase& test,uint8_t (&expected)[4]) {
    // Independent GL 2.0 equations 3.27-3.29: half ties round downward,
    // and the point-min/linear-mag mip boundary is lambda=0.5.
    const float lambda=test.lambda+test.bias;
    const float boundary=test.min==Filter::Point && test.mag==Filter::Linear && test.mipmaps?.5f:0;
    float lod=lambda<=boundary || !test.mipmaps?0:std::clamp(lambda,0.0f,3.0f);
    const unsigned lower=unsigned(test.mip==Filter::Linear?std::floor(lod):std::max(std::ceil(lod+.5f)-1,0.0f));
    const unsigned upper=test.mip==Filter::Linear?std::min(lower+1,3u):lower;
    const float fraction=test.mip==Filter::Linear?lod-float(lower):0;
    for(unsigned lane=0;lane<4;++lane)
        expected[lane]=uint8_t(std::lround(float(colors[lower][lane])*(1-fraction)+float(colors[upper][lane])*fraction));
}
std::vector<uint8_t> checker(const TextureDesc& desc,unsigned mip) {
    const unsigned width=std::max(desc.width>>mip,1u),height=std::max(desc.height>>mip,1u);
    std::vector<uint8_t> data(texture_level_size(desc,mip));
    if(desc.format==TextureFormat::RGBA8) {
        for(unsigned y=0;y<height;++y) for(unsigned x=0;x<width;++x)
            std::memcpy(data.data()+4*(y*width+x),colors[((x+y+mip)&1)*2],4);
    } else {
        const unsigned block_bytes=desc.format==TextureFormat::BC1?8:16,columns=(width+3)/4;
        for(unsigned y=0;y<(height+3)/4;++y) for(unsigned x=0;x<columns;++x) {
            auto* encoded=data.data()+(y*columns+x)*block_bytes;
            if(desc.format==TextureFormat::BC2){std::memset(encoded,255,8);encoded+=8;}
            // Red > blue: selectors 0/1 retain exact primaries on BC1 and BC2.
            encoded[0]=0;encoded[1]=0xF8;encoded[2]=0x1F;encoded[3]=0;
            uint32_t selectors=0;
            for(unsigned row=0;row<4;++row)for(unsigned column=0;column<4;++column)
                selectors|=((column+row+mip)&1)<<(2*(row*4+column));
            std::memcpy(encoded+4,&selectors,4);
        }
    }
    return data;
}
float checker_red(unsigned width,unsigned height,unsigned mip,bool linear,float u,float v) {
    // Independent logical texels, clamp addressing and bilinear equation.
    // No native padded dimensions, Cg helper or GPU readback enters this oracle.
    const auto red=[=](int x,int y) {
        x=std::clamp(x,0,int(width)-1);y=std::clamp(y,0,int(height)-1);
        return ((unsigned(x)+unsigned(y)+mip)&1)?0.0f:255.0f;
    };
    if(!linear)return red(int(std::floor(u*float(width))),int(std::floor(v*float(height))));
    const float x=u*float(width)-.5f,y=v*float(height)-.5f;
    const int ix=int(std::floor(x)),iy=int(std::floor(y));
    const float fx=x-float(ix),fy=y-float(iy);
    return (red(ix,iy)*(1-fx)+red(ix+1,iy)*fx)*(1-fy)+
           (red(ix,iy+1)*(1-fx)+red(ix+1,iy+1)*fx)*fy;
}
void checker_reference(const TextureDesc& desc,const LodCase& test,uint8_t (&expected)[4]) {
    const float lambda=test.lambda+test.bias;
    const float boundary=test.min==Filter::Point && test.mag==Filter::Linear && test.mipmaps?.5f:0;
    const bool magnify=lambda<=boundary;
    const bool linear=(magnify?test.mag:test.min)==Filter::Linear;
    const float lod=magnify || !test.mipmaps?0:std::clamp(lambda,0.0f,3.0f);
    const unsigned lower=unsigned(test.mip==Filter::Linear?std::floor(lod):std::max(std::ceil(lod+.5f)-1,0.0f));
    const unsigned upper=test.mip==Filter::Linear?std::min(lower+1,3u):lower;
    const float fraction=test.mip==Filter::Linear?lod-float(lower):0;
    const auto sample=[&](unsigned level){return checker_red(std::max(desc.width>>level,1u),std::max(desc.height>>level,1u),level,linear,checker_u,checker_v);};
    const float red=sample(lower)*(1-fraction)+sample(upper)*fraction;
    expected[0]=uint8_t(std::lround(red));expected[1]=0;expected[2]=uint8_t(std::lround(255-red));expected[3]=255;
}
}

bool sampler_checks(rhi::GxmDiagnosticBackend& backend,unsigned& frames,std::string& error) {
    using namespace rhi;
    unsigned references=0; TextureId id=910000;
    constexpr unsigned dimensions[][2]={{16,8},{9,5},{5,9}};
    for(auto format:{TextureFormat::RGBA8,TextureFormat::BC1,TextureFormat::BC2}) {
        for(const auto& size:dimensions) {
            const TextureDesc desc{format,size[0],size[1],4};
            auto initial=begin(frames); initial.create_texture(id,desc);
            for(unsigned mip=0;mip<4;++mip) { const auto data=solid(desc,mip,mip); initial.update_texture(id,mip,data.data(),data.size()); }
            if(!execute(backend,initial,frames,error)) return false;
            const auto uploaded=backend.texture_statistics().uploaded_bytes;
            for(auto test:lod_cases) {
                // A 2/9 or 2/5 UV derivative cannot be represented exactly in
                // float. NPOT cases straddle the tie instead; exact ties use
                // the POT fixture's binary-exact footprint and zero-w path.
                if(test.zero_w && (desc.width & (desc.width-1)))
                    test.bias += test.lambda==2?.03125f:-.03125f;
                Sampler sampler; sampler.min=test.min; sampler.mag=test.mag; sampler.mip=test.mip;
                sampler.lod_bias=test.bias; sampler.mipmaps=test.mipmaps;
                auto frame=begin(frames); uint8_t expected[4]{}; lod_reference(test,expected);
                sceClibPrintf("GXM sampler case format %u size %ux%u lambda %.5f bias %.5f\n",unsigned(format),size[0],size[1],double(test.lambda),double(test.bias));
                // Private float-bit traces (sampler-trace-v1/v2) show the SGX
                // interpolating constant w=1 as 0.999984741 at x560. The
                // projected derivative then crosses an analytic exact tie.
                // M5 PROJECT2D defines w=0 as identity; use that exact path for
                // tie arithmetic and keep unit-w cases on both sides of it.
                if(!triplet(backend,frame,id,sampler,.5f,.5f,std::exp2(test.lambda)/float(desc.width),expected,frames,error,test.zero_w?0.0f:1.0f)) return false;
                references+=3;
            }
            if(backend.texture_statistics().uploaded_bytes!=uploaded) { error="GXM sampler static mip reuse uploaded bytes"; return false; }
            auto retired=begin(frames); retired.destroy_texture(id++);
            if(!execute(backend,retired,frames,error)) return false;
        }
        const TextureDesc desc{format,format==TextureFormat::RGBA8?2u:8u,format==TextureFormat::RGBA8?2u:8u,1};
        auto mirror=begin(frames); mirror.create_texture(id,desc);
        std::vector<uint8_t> bytes(texture_level_size(desc,0));
        for(unsigned color=0;color<4;++color) {
            if(format==TextureFormat::RGBA8) std::memcpy(bytes.data()+color*4,colors[color],4);
            else block(bytes.data()+color*(format==TextureFormat::BC1?8:16),format,color);
        }
        mirror.update_texture(id,0,bytes.data(),bytes.size());
        if(!execute(backend,mirror,frames,error)) return false;
        for(unsigned axis=0;axis<2;++axis) for(float coordinate:{-.125f,1.125f,2.125f,-1.125f,0.0f}) {
            Sampler sampler; sampler.min=sampler.mag=coordinate==0?Filter::Linear:Filter::Point;
            sampler.mipmaps=false; sampler.u=sampler.v=AddressMode::Clamp;
            (axis?sampler.v:sampler.u)=AddressMode::Mirror;
            const unsigned color=coordinate==1.125f || coordinate==-1.125f?(axis?2u:1u):0u;
            auto frame=begin(frames);
            if(!triplet(backend,frame,id,sampler,axis?.25f:coordinate,axis?coordinate:.25f,0,colors[color],frames,error)) return false;
            references+=3;
        }
        auto retire=begin(frames); retire.destroy_texture(id++);
        if(!execute(backend,retire,frames,error)) return false;
        // An in-flight whole mip update must preserve the predecessor draw and
        // every unchanged level; the partial-mip CDRAM preservation is counted.
        const TextureDesc chain{format,9,5,4}; auto update=begin(frames); update.create_texture(id,chain);
        for(unsigned mip=0;mip<4;++mip) { const auto data=solid(chain,mip,mip); update.update_texture(id,mip,data.data(),data.size()); }
        Sampler sampler; sampler.min=sampler.mag=Filter::Linear; sampler.mip=Filter::Point;
        draw(update,id,sampler,0,.5f,.5f,2.0f/9,left_edges[0],right_edges[0]);
        const auto changed=solid(chain,1,3); update.update_texture(id,1,changed.data(),changed.size());
        draw(update,id,sampler,0,.5f,.5f,2.0f/9,left_edges[1],right_edges[1]);
        draw(update,id,sampler,0,.5f,.5f,0,left_edges[2],right_edges[2]); update.destroy_texture(id++);
        const auto before=backend.texture_statistics();
        if(!execute(backend,update,frames,error) || !pixel(backend,read_x[0],colors[1],error) ||
            !pixel(backend,read_x[1],colors[3],error) || !pixel(backend,read_x[2],colors[0],error)) return false;
        if(backend.texture_statistics().preserved_bytes<=before.preserved_bytes) { error="GXM partial mip preservation was not counted"; return false; }
        references+=3;
    }
    // Nonconstant mip levels expose within-level min/mag choice, logical NPOT
    // dimensions and bilinear/trilinear interpolation that solid colors cannot.
    constexpr LodCase checker_cases[]={
        {-1,0,Filter::Point,Filter::Linear,Filter::Point},
        {-1,0,Filter::Linear,Filter::Point,Filter::Linear},
        {.25f,0,Filter::Point,Filter::Linear,Filter::Point},
        {.75f,0,Filter::Point,Filter::Linear,Filter::Point},
        {1.25f,0,Filter::Linear,Filter::Point,Filter::Point},
        {1.25f,0,Filter::Linear,Filter::Point,Filter::Linear},
        {2.25f,0,Filter::Point,Filter::Linear,Filter::Linear},
        {1.25f,.03125f,Filter::Linear,Filter::Point,Filter::Linear,false}};
    for(auto format:{TextureFormat::RGBA8,TextureFormat::BC1,TextureFormat::BC2})for(const auto& size:dimensions) {
        const TextureDesc desc{format,size[0],size[1],4};
        auto initial=begin(frames);initial.create_texture(id,desc);
        for(unsigned mip=0;mip<4;++mip){const auto data=checker(desc,mip);initial.update_texture(id,mip,data.data(),data.size());}
        if(!execute(backend,initial,frames,error))return false;
        const auto uploaded=backend.texture_statistics().uploaded_bytes;
        for(const auto& test:checker_cases) {
            Sampler sampler;sampler.min=test.min;sampler.mag=test.mag;sampler.mip=test.mip;
            sampler.mipmaps=test.mipmaps;sampler.lod_bias=test.bias;sampler.u=sampler.v=AddressMode::Clamp;
            uint8_t expected[4]{};checker_reference(desc,test,expected);auto frame=begin(frames);
            sceClibPrintf("GXM checker case format %u size %ux%u lambda %.5f min %u mag %u mip %u enabled %u\n",unsigned(format),size[0],size[1],double(test.lambda),unsigned(test.min),unsigned(test.mag),unsigned(test.mip),unsigned(test.mipmaps));
            if(!triplet(backend,frame,id,sampler,checker_u,checker_v,std::exp2(test.lambda)/float(desc.width),expected,frames,error))return false;
            references+=3;
        }
        if(backend.texture_statistics().uploaded_bytes!=uploaded){error="GXM checker static reuse uploaded bytes";return false;}
        auto destroyed=begin(frames);destroyed.destroy_texture(id++);
        if(!execute(backend,destroyed,frames,error))return false;
    }
    auto retired=begin(frames);
    if(!execute(backend,retired,frames,error) || backend.texture_statistics().resident_images!=0) { error="GXM sampler revisions did not retire"; return false; }
    sceClibPrintf("GXM sampler PASS: %u independent fixed/generic/specialized references; mips, NPOT, min/mag, bias, mirror and partial revisions; %u frames\n",references,frames);
    return true;
}
