#include "sampler_checks.h"
#include "combiner_cases.h"
#include "gxm/diagnostic_support.h"
#include "smoke_log.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace {
using namespace rhi;
constexpr uint8_t colors[][4]={{255,0,0,255},{0,255,0,255},{0,0,255,255},{255,255,255,255}};
constexpr uint16_t endpoints[]={0xF800,0x07E0,0x001F,0xFFFF};
constexpr unsigned read_x[]={80,320,560};
// Mip selection is the SGX's (M17-D1: texture filtering by the hardware, as production does; M17-D7: mip Point is
// MIP_FILTER_DISABLED, mip Linear MIP_FILTER_ENABLED, the control words vitaGL's textures.c binds for GL_*_MIPMAP_NEAREST
// and GL_*_MIPMAP_LINEAR). A sweep on the devkit (2026-10-17: a 16x8 RGBA8 chain of solid levels, lambda -1 to 2.94 in
// sixteenths, both mip filters) measured how it differs from GL 2.0's equations 3.27-3.29: the nearest level switches
// between lambda 0.5 and 0.5625, 1.5625 and 1.625, 2.5 and 2.5625 (GL: at 0.5, 1.5, 2.5, ties down), and the trilinear
// fraction follows about 2^f - 1 for lambda = n + f (0.414 at f = 0.5, 0.189 at f = 0.25; GL: f). Even an integer
// lambda is not exact: the combiner programs' projected (dependent) reads put the LOD a hair under 1, which blended 1.6%
// of level 0 in (red 4 of 255, the same devkit session). So every reference case keeps its LOD (lambda plus bias) at
// least 0.2 from a level boundary of either rule, and mip Linear only where one level remains (below level 0 or past the last
// level); within those limits GL's equations and the hardware agree and the references stay GL's, independent of the
// device. Cases on a boundary (the M16 diagnostic's 0.49/0.51 and half-level ties, which it met by selecting levels in
// the shader) and trilinear fractions test the hardware's arithmetic, not the renderer, and are gone; what the renderer
// decides for mip Linear (MIP_FILTER_ENABLED blends the two levels around the LOD) is checked by blended() below.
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
        // flags make a second combiner program without changing the reference value.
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
bool execute(SmokeRenderer& backend,FrameList& frame,unsigned& frames,std::string& error) {
    frame.end_pass(); frame.present();
    if(!backend.execute(frame,error)) return false;
    frame.reset(); ++frames; return true;
}
bool pixel(SmokeRenderer& backend,unsigned x,const uint8_t* expected,std::string& error) {
    uint8_t actual[4]{};
    if(!backend.read_pixel(x,240,actual,error)) return false;
    if(!backend.compares()) return true;   // collecting: nothing was drawn (smoke_renderer.h)
    for(unsigned lane=0;lane<4;++lane) if(std::abs(int(actual[lane])-int(expected[lane]))>2) {
        char message[160]; std::snprintf(message,sizeof(message),"GXM sampler pixel x %u lane %u: %u vs %u",x,lane,unsigned(actual[lane]),unsigned(expected[lane]));
        error=message; return false;
    }
    return true;
}
// The pixel blends level 1 (green) and level 2 (blue) of a solid chain and nothing else: no red (levels 0 and 3), both
// colours present, their sum the full byte. A discrete check of the mip filter's enable bit, not of its fraction.
bool blended(SmokeRenderer& backend,unsigned x,std::string& error) {
    uint8_t actual[4]{};
    if(!backend.read_pixel(x,240,actual,error)) return false;
    if(!backend.compares()) return true;   // collecting: nothing was drawn (smoke_renderer.h)
    const int sum=int(actual[1])+int(actual[2]);
    if(actual[0]>2 || actual[1]<32 || actual[2]<32 || std::abs(sum-255)>3 || actual[3]<253) {
        char message[160]; std::snprintf(message,sizeof(message),"GXM sampler pixel x %u is not a level 1/2 blend: %u %u %u %u",
            x,unsigned(actual[0]),unsigned(actual[1]),unsigned(actual[2]),unsigned(actual[3]));
        error=message; return false;
    }
    return true;
}
bool triplet(SmokeRenderer& backend,FrameList& frame,TextureId id,const Sampler& sampler,
             float u,float v,float slope,const uint8_t* expected,unsigned& frames,std::string& error,
             float projection_w=1) {
    // Three fragment programs read the same texel: the stage program and two combiner programs with different structural
    // flags (each is its own bank key now; the diagnostic's generic/specialized split is gone).
    for(unsigned path=0;path<3;++path) draw(frame,id,sampler,path,u,v,slope,left_edges[path],right_edges[path],projection_w);
    if(!execute(backend,frame,frames,error)) return false;
    for(auto x:read_x) if(!pixel(backend,x,expected,error)) return false;
    return true;
}
struct LodCase { float lambda,bias; Filter min,mag,mip; bool mipmaps=true; };
constexpr LodCase lod_cases[]={
    {-1,0,Filter::Point,Filter::Linear,Filter::Point},
    {-1,0,Filter::Linear,Filter::Point,Filter::Linear},
    {.25f,0,Filter::Point,Filter::Linear,Filter::Point},      // level 0 (GL magnifies below 0.5, the SGX minifies at level 0)
    {.75f,0,Filter::Point,Filter::Linear,Filter::Point},      // level 1
    {.25f,.5f,Filter::Point,Filter::Point,Filter::Point},     // bias in the control word (an eighth, M17-D8 rule 2): level 1
    {.25f,.53125f,Filter::Linear,Filter::Linear,Filter::Point},   // bias by tex2Dbias (not an eighth, rule 3): level 1
    {1.25f,-1,Filter::Linear,Filter::Linear,Filter::Point},   // a negative control-word bias: level 0
    {1.25f,0,Filter::Point,Filter::Point,Filter::Point},
    {2.25f,0,Filter::Point,Filter::Point,Filter::Point},
    {5.75f,0,Filter::Linear,Filter::Linear,Filter::Linear},   // past the last level: level 3 alone
    {1,0,Filter::Linear,Filter::Linear,Filter::Linear,false}}; // mip count 1: level 0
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
// The level a checker case samples (its LOD is never between two levels of a mip Linear case, see lod_cases) and a point
// just past the centre of one texel there: M17-D15.3 samples at texel centres, so the within-level filter is not under
// test and the checkerboard checks each level's own texels. Just past it, because the SGX truncates the bilinear
// fraction to 64ths (texture_checks.cpp) and its interpolated coordinate can land a hair under the exact centre: the
// fraction 1 - e became 63/64 and drew 251 for an interior red texel between blue ones (the devkit, 2026-10-17). A 1/256
// texel step past the centre truncates to the texel itself on the device, and GL's exact bilinear reference moves by at
// most 1/256 of the step to a neighbour, under one byte.
unsigned checker_level(const LodCase& test) {
    const float lambda=test.lambda+test.bias;
    const float boundary=test.min==Filter::Point && test.mag==Filter::Linear && test.mipmaps?.5f:0;
    const float lod=lambda<=boundary || !test.mipmaps?0:std::clamp(lambda,0.0f,3.0f);
    return unsigned(test.mip==Filter::Linear?std::floor(lod):std::max(std::ceil(lod+.5f)-1,0.0f));
}
void checker_coordinate(const TextureDesc& desc,unsigned level,float& u,float& v) {
    const unsigned width=std::max(desc.width>>level,1u),height=std::max(desc.height>>level,1u);
    // Texel (5,3) of the 16x8 level 0, scaled to the level: (2,1), (1,0), (0,0); for 8x16, (2,6), (1,3), (0,1), (0,0).
    constexpr float past_centre=.5f+1.0f/256;
    u=(float(width*5/16)+past_centre)/float(width); v=(float(height*3/8)+past_centre)/float(height);
}
void checker_reference(const TextureDesc& desc,const LodCase& test,float u,float v,uint8_t (&expected)[4]) {
    const float lambda=test.lambda+test.bias;
    const float boundary=test.min==Filter::Point && test.mag==Filter::Linear && test.mipmaps?.5f:0;
    const bool magnify=lambda<=boundary;
    const bool linear=(magnify?test.mag:test.min)==Filter::Linear;
    const float lod=magnify || !test.mipmaps?0:std::clamp(lambda,0.0f,3.0f);
    const unsigned lower=unsigned(test.mip==Filter::Linear?std::floor(lod):std::max(std::ceil(lod+.5f)-1,0.0f));
    const unsigned upper=test.mip==Filter::Linear?std::min(lower+1,3u):lower;
    const float fraction=test.mip==Filter::Linear?lod-float(lower):0;
    const auto sample=[&](unsigned level){return checker_red(std::max(desc.width>>level,1u),std::max(desc.height>>level,1u),level,linear,u,v);};
    const float red=sample(lower)*(1-fraction)+sample(upper)*fraction;
    expected[0]=uint8_t(std::lround(red));expected[1]=0;expected[2]=uint8_t(std::lround(255-red));expected[3]=255;
}
}

bool sampler_checks(SmokeRenderer& backend,unsigned& frames,std::string& error) {
    using namespace rhi;
    unsigned references=0; TextureId id=910000;
    // Power-of-two sizes only: the texture arena refuses the others (M17-D7, xd3d8 creates none).
    constexpr unsigned dimensions[][2]={{16,8},{8,16}};
    for(auto format:{TextureFormat::RGBA8,TextureFormat::BC1,TextureFormat::BC2}) {
        for(const auto& size:dimensions) {
            const TextureDesc desc{format,size[0],size[1],4};
            auto initial=begin(frames); initial.create_texture(id,desc);
            for(unsigned mip=0;mip<4;++mip) { const auto data=solid(desc,mip,mip); initial.update_texture(id,mip,data.data(),data.size()); }
            if(!execute(backend,initial,frames,error)) return false;
            for(auto test:lod_cases) {
                Sampler sampler; sampler.min=test.min; sampler.mag=test.mag; sampler.mip=test.mip;
                sampler.lod_bias=test.bias; sampler.mipmaps=test.mipmaps;
                auto frame=begin(frames); uint8_t expected[4]{}; lod_reference(test,expected);
                smoke_log("GXM sampler case format %u size %ux%u lambda %.5f bias %.5f\n",unsigned(format),size[0],size[1],double(test.lambda),double(test.bias));
                if(!triplet(backend,frame,id,sampler,.5f,.5f,std::exp2(test.lambda)/float(desc.width),expected,frames,error)) return false;
                references+=3;
            }
            {
                // Trilinear between levels 1 and 2 (lambda 1.5) on all three fragment programs.
                Sampler sampler; sampler.min=sampler.mag=sampler.mip=Filter::Linear;
                auto frame=begin(frames);
                for(unsigned path=0;path<3;++path)
                    draw(frame,id,sampler,path,.5f,.5f,std::exp2(1.5f)/float(desc.width),left_edges[path],right_edges[path]);
                if(!execute(backend,frame,frames,error)) return false;
                for(auto x:read_x) if(!blended(backend,x,error)) return false;
                references+=3;
            }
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
        // A mip update between two draws of one frame applies before the first draw (M17-D4): the draw recorded before
        // it samples the new level too, and the levels the update leaves alone keep their texels. (Copy on write,
        // M17-D7, protects scenes of earlier frames only; the desktop shim tests cover it.)
        const TextureDesc chain{format,16,8,4}; auto update=begin(frames); update.create_texture(id,chain);
        for(unsigned mip=0;mip<4;++mip) { const auto data=solid(chain,mip,mip); update.update_texture(id,mip,data.data(),data.size()); }
        Sampler sampler; sampler.min=sampler.mag=Filter::Linear; sampler.mip=Filter::Point;
        draw(update,id,sampler,0,.5f,.5f,2.0f/16,left_edges[0],right_edges[0]);
        const auto changed=solid(chain,1,3); update.update_texture(id,1,changed.data(),changed.size());
        draw(update,id,sampler,0,.5f,.5f,2.0f/16,left_edges[1],right_edges[1]);
        draw(update,id,sampler,0,.5f,.5f,0,left_edges[2],right_edges[2]); update.destroy_texture(id++);
        if(!execute(backend,update,frames,error) || !pixel(backend,read_x[0],colors[3],error) ||
            !pixel(backend,read_x[1],colors[3],error) || !pixel(backend,read_x[2],colors[0],error)) return false;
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
        {2.25f,0,Filter::Point,Filter::Point,Filter::Point},
        {3.25f,0,Filter::Linear,Filter::Linear,Filter::Linear},
        {1.25f,.03125f,Filter::Linear,Filter::Point,Filter::Linear,false}};
    for(auto format:{TextureFormat::RGBA8,TextureFormat::BC1,TextureFormat::BC2})for(const auto& size:dimensions) {
        const TextureDesc desc{format,size[0],size[1],4};
        auto initial=begin(frames);initial.create_texture(id,desc);
        for(unsigned mip=0;mip<4;++mip){const auto data=checker(desc,mip);initial.update_texture(id,mip,data.data(),data.size());}
        if(!execute(backend,initial,frames,error))return false;
        for(const auto& test:checker_cases) {
            Sampler sampler;sampler.min=test.min;sampler.mag=test.mag;sampler.mip=test.mip;
            sampler.mipmaps=test.mipmaps;sampler.lod_bias=test.bias;sampler.u=sampler.v=AddressMode::Clamp;
            float u=0,v=0;checker_coordinate(desc,checker_level(test),u,v);
            uint8_t expected[4]{};checker_reference(desc,test,u,v,expected);auto frame=begin(frames);
            smoke_log("GXM checker case format %u size %ux%u lambda %.5f min %u mag %u mip %u enabled %u\n",unsigned(format),size[0],size[1],double(test.lambda),unsigned(test.min),unsigned(test.mag),unsigned(test.mip),unsigned(test.mipmaps));
            if(!triplet(backend,frame,id,sampler,u,v,std::exp2(test.lambda)/float(desc.width),expected,frames,error))return false;
            references+=3;
        }
        auto destroyed=begin(frames);destroyed.destroy_texture(id++);
        if(!execute(backend,destroyed,frames,error))return false;
    }
    auto retired=begin(frames);
    if(!execute(backend,retired,frames,error)) return false;
    smoke_log("GXM sampler PASS: %u independent stage/combiner references at texel centres; mips, min/mag, bias, mirror and mip updates; %u frames\n",references,frames);
    return true;
}
