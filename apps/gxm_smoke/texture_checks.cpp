#include "texture_checks.h"
#include <psp2/kernel/clib.h>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>

namespace {
constexpr rhi::TextureId kTexture = 100;
constexpr uint8_t kShade[4] = {128,192,64,160};
constexpr uint8_t kPixels[6][4] = {{224,32,80,128},{16,192,48,224},{64,96,240,64},
    {160,48,208,192},{32,224,128,96},{208,144,16,240}};

rhi::FrameList begin(unsigned frames) {
    rhi::FrameList frame;
    frame.begin_frame(1000 + frames); frame.begin_pass({}, {});
    return frame;
}
rhi::StageKey select_texture() {
    rhi::StageKey stage;
    stage.color_op = stage.alpha_op = rhi::StageOp::SelectArg1;
    return stage;
}
void draw(rhi::FrameList& frame, const rhi::StageKey& stage, float u, float v,
          const rhi::Sampler& sampler = {}, float left = -1, float right = 1, unsigned count = 4,
          rhi::TextureId texture = kTexture) {
    std::vector<float> vertices(size_t(count) * 12);
    const float xy[4][2] = {{left,-1},{right,-1},{left,1},{right,1}};
    for (unsigned i = 0; i < count; ++i) {
        auto* vertex = vertices.data() + size_t(i) * 12;
        vertex[0] = xy[i % 4][0]; vertex[1] = xy[i % 4][1]; vertex[2] = .5f; vertex[3] = 1;
        for (unsigned c = 0; c < 4; ++c) vertex[4 + c] = float(kShade[c]) / 255;
        vertex[8] = u; vertex[9] = v; vertex[11] = 1;
    }
    rhi::DrawCall call;
    call.layout.stride = 48; call.layout.count = 3;
    call.layout.attributes[0] = {rhi::AttribSlot::Position, rhi::AttribType::Float4, 0};
    call.layout.attributes[1] = {rhi::AttribSlot::Diffuse, rhi::AttribType::Float4, 16};
    call.layout.attributes[2] = {rhi::AttribSlot::Tex0, rhi::AttribType::Float4, 32};
    call.program.stages[0] = stage; call.textures[0] = {texture, sampler};
    call.count = count; call.prim = rhi::Prim::TriangleStrip;
    call.vertices = frame.append(vertices.data(), vertices.size() * sizeof(float));
    frame.draw(call);
}
bool execute(rhi::GxmDiagnosticBackend& backend, rhi::FrameList& frame, unsigned& frames, std::string& err) {
    frame.end_pass(); frame.present();
    if (!backend.execute(frame, err)) return false;
    // Destroy both arena and separately owned upload sources immediately.
    if (!frame.arena().empty())
        std::memset(frame.arena_bytes({0, static_cast<uint32_t>(frame.arena().size())}), 0xA5, frame.arena().size());
    frame.reset(); ++frames;
    return true;
}
bool pixel(rhi::GxmDiagnosticBackend& backend, unsigned x, const uint8_t* expected, std::string& err) {
    uint8_t actual[4]{};
    if (!backend.read_pixel(x, 240, actual, err)) return false;
    for (unsigned c = 0; c < 4; ++c) if (std::abs(int(actual[c]) - int(expected[c])) > 2) {
        char message[180];
        std::snprintf(message, sizeof message, "GXM texture pixel x %u lane %u: %u vs %u",
            x, c, unsigned(actual[c]), unsigned(expected[c]));
        err = message; return false;
    }
    return true;
}
float operation(rhi::StageOp op, float a, float b, float alpha) {
    switch (op) {
    case rhi::StageOp::Modulate: return a * b;
    case rhi::StageOp::SelectArg1: return a;
    case rhi::StageOp::SelectArg2: return b;
    case rhi::StageOp::BlendTextureAlpha: return a * alpha + b * (1 - alpha);
    case rhi::StageOp::Disable: return b;
    }
    return 0;
}
void reference(const rhi::StageKey& stage, const uint8_t* texel, uint8_t (&out)[4]) {
    for (unsigned c = 0; c < 4; ++c) {
        const bool alpha = c == 3;
        const auto op = alpha ? stage.alpha_op : stage.color_op;
        const auto arg1 = alpha ? stage.alpha_arg1 : stage.color_arg1;
        const auto arg2 = alpha ? stage.alpha_arg2 : stage.color_arg2;
        const auto arg = [&](rhi::StageArg value) { return float(value == rhi::StageArg::Texture ? texel[c] : kShade[c]) / 255; };
        const float value = alpha && op == rhi::StageOp::Disable ? float(kShade[c]) / 255 :
            operation(op, arg(arg1), arg(arg2), float(texel[3]) / 255);
        out[c] = static_cast<uint8_t>(std::lround(std::clamp(value, 0.0f, 1.0f) * 255));
    }
}
}

namespace {
void encoded_block(uint8_t* block, bool bc2, uint16_t color, uint8_t alpha=15) {
    if (bc2) { std::memset(block,alpha*17,8); block+=8; }
    block[0]=block[2]=uint8_t(color); block[1]=block[3]=uint8_t(color>>8);
    std::memset(block+4,0,4);
}
bool compressed_checks(rhi::GxmDiagnosticBackend& backend,unsigned& frames,std::string& err) {
    const uint16_t colors[]={0xF800,0x07E0,0x001F,0xFFFF,0xFFE0,0xF81F,0x07FF,0};
    const uint8_t rgba[][4]={{255,0,0,255},{0,255,0,255},{0,0,255,255},{255,255,255,255},
        {255,255,0,255},{255,0,255,255},{0,255,255,255},{0,0,0,255}};
    const unsigned sizes[][2]={{16,8},{8,16},{9,5},{5,9},{1,1},{3,2}};
    rhi::Sampler point; point.min=point.mag=rhi::Filter::Point;
    point.u=point.v=rhi::AddressMode::Clamp; point.mipmaps=false;
    rhi::TextureId id=900000;
    unsigned checked=0;
    for(bool bc2:{false,true}) for(const auto& size:sizes) {
        const unsigned width=size[0],height=size[1],columns=(width+3)/4,rows=(height+3)/4;
        const unsigned block_bytes=bc2?16:8,count=columns*rows;
        std::vector<uint8_t> blocks(count*block_bytes);
        for(unsigned block=0;block<count;++block)
            encoded_block(blocks.data()+block*block_bytes,bc2,colors[block%8],uint8_t(block%16));
        auto f=begin(frames); f.create_texture(id,{bc2?rhi::TextureFormat::BC2:rhi::TextureFormat::BC1,width,height,1});
        f.update_texture(id,0,blocks.data(),blocks.size());
        for(unsigned block=0;block<count;++block) {
            const unsigned x=std::min((block%columns)*4+2,width-1),y=std::min((block/columns)*4+2,height-1);
            draw(f,select_texture(),(float(x)+.5f)/float(width),(float(y)+.5f)/float(height),point,
                -1+2*float(block)/float(count),-1+2*float(block+1)/float(count),4,id);
        }
        const auto before=backend.texture_statistics();
        if(!execute(backend,f,frames,err)) return false;
        std::fill(blocks.begin(),blocks.end(),0xA5);
        if(backend.texture_statistics().uploaded_bytes-before.uploaded_bytes!=blocks.size()) {
            err="GXM compressed upload expanded or omitted source blocks"; return false;
        }
        for(unsigned block=0;block<count;++block) {
            uint8_t expected[4]; std::memcpy(expected,rgba[block%8],4);
            if(bc2) expected[3]=uint8_t((block%16)*17);
            if(!pixel(backend,unsigned((float(block)+.5f)*640/float(count)),expected,err)) return false;
            ++checked;
        }
        // A later frame must sample the unchanged compressed revision without
        // another upload. Source and queued frame bytes were already poisoned.
        const auto uploaded=backend.texture_statistics().uploaded_bytes;
        auto reused=begin(frames); draw(reused,select_texture(),.5f/float(width),.5f/float(height),point,-1,1,4,id);
        uint8_t first[4]; std::memcpy(first,rgba[0],4); if(bc2) first[3]=0;
        reused.destroy_texture(id);
        if(!execute(backend,reused,frames,err) || !pixel(backend,320,first,err) ||
            backend.texture_statistics().uploaded_bytes!=uploaded) return false;
        ++id;
    }
    for(bool bc2:{false,true}) {
        const unsigned bytes=bc2?16:8; uint8_t block[16]{};
        auto f=begin(frames); f.create_texture(id,{bc2?rhi::TextureFormat::BC2:rhi::TextureFormat::BC1,4,4,1});
        encoded_block(block,bc2,0xF800); f.update_texture(id,0,block,bytes);
        draw(f,select_texture(),.5f,.5f,point,-1,0,4,id);
        encoded_block(block,bc2,0x07E0); f.update_texture(id,0,block,bytes);
        draw(f,select_texture(),.5f,.5f,point,0,1,4,id); f.destroy_texture(id);
        const auto before=backend.texture_statistics();
        if(!execute(backend,f,frames,err) || !pixel(backend,160,rgba[0],err) || !pixel(backend,480,rgba[1],err)) return false;
        const auto after=backend.texture_statistics();
        if(after.copied_images!=before.copied_images+1 || after.uploaded_bytes!=before.uploaded_bytes+2*bytes) {
            err="GXM compressed same-frame copy-on-write counters differ"; return false;
        }
        ++id;
    }
    // Independent DXT1 three-color/transparent and DXT3 four-color rules.
    for(bool bc2:{false,true}) {
        uint8_t block[16]{}; if(bc2) std::memset(block,0xAA,8);
        auto* color=block+(bc2?8:0); color[0]=0xE0;color[1]=7;color[2]=0;color[3]=0xF8;
        std::memset(color+4,0xE4,4); // Each row's selectors are 0,1,2,3.
        auto f=begin(frames); f.create_texture(id,{bc2?rhi::TextureFormat::BC2:rhi::TextureFormat::BC1,4,4,1});
        f.update_texture(id,0,block,bc2?16:8);
        for(unsigned x=0;x<4;++x) draw(f,select_texture(),(float(x)+.5f)/4,.375f,point,-1+float(x)/2,-.5f+float(x)/2,4,id);
        f.destroy_texture(id); if(!execute(backend,f,frames,err)) return false;
        const uint8_t expected1[][4]={{0,255,0,255},{255,0,0,255},{128,128,0,255},{0,0,0,0}};
        const uint8_t expected2[][4]={{0,255,0,170},{255,0,0,170},{85,170,0,170},{170,85,0,170}};
        for(unsigned x=0;x<4;++x) if(!pixel(backend,x*160+80,bc2?expected2[x]:expected1[x],err)) return false;
        ++id; checked+=4;
    }
    {
        uint8_t block[16]{}; encoded_block(block,true,0x07E0,10); std::memset(block+12,0xFF,4);
        auto f=begin(frames); f.create_texture(id,{rhi::TextureFormat::BC2,4,4,1});
        f.update_texture(id,0,block,16); draw(f,select_texture(),.5f,.5f,point,-1,1,4,id);
        f.destroy_texture(id); const uint8_t expected[]={0,255,0,170};
        if(!execute(backend,f,frames,err) || !pixel(backend,320,expected,err)) return false;
        ++checked;
    }
    auto retired=begin(frames);
    if(!execute(backend,retired,frames,err) || backend.texture_statistics().resident_images!=0) {
        err="GXM compressed revisions did not retire after fragments"; return false;
    }
    sceClibPrintf("GXM compressed PASS: %u point references, BC1/BC2 encoded blocks, rectangular/NPOT/partial storage, static reuse, alpha/selectors and same-frame revisions\n",checked);
    return true;
}
}

bool check_textures(rhi::GxmDiagnosticBackend& backend, unsigned& frames, std::string& err) {
    const auto start = backend.texture_statistics();
    rhi::Sampler point;
    point.min = point.mag = rhi::Filter::Point;
    point.mipmaps = false; point.u = point.v = rhi::AddressMode::Clamp;
    // Odd width and asymmetric rows expose native pitch, channel and V errors.
    for (unsigned texel = 0; texel < 6; ++texel) {
        auto frame = begin(frames);
        if (!texel) {
            frame.create_texture(kTexture, {rhi::TextureFormat::RGBA8,3,2,1});
            frame.update_texture(kTexture, 0, kPixels, sizeof kPixels);
        }
        draw(frame, select_texture(), (float(texel % 3) + .5f) / 3, (float(texel / 3) + .5f) / 2, point);
        if (!execute(backend, frame, frames, err) || !pixel(backend, 320, kPixels[texel], err)) return false;
    }
    // Independent RGB/alpha operations, including texture-alpha interpolation.
    for (unsigned filter = 0; filter < 2; ++filter)
    for (unsigned rgb = 1; rgb <= 4; ++rgb) for (unsigned alpha = 0; alpha <= 4; ++alpha) {
        auto stage = select_texture();
        stage.color_op = static_cast<rhi::StageOp>(rgb);
        stage.alpha_op = static_cast<rhi::StageOp>(alpha);
        stage.color_arg2 = stage.alpha_arg2 = rhi::StageArg::Diffuse;
        if (rgb == 3) std::swap(stage.color_arg1, stage.color_arg2);
        if (alpha == 3) std::swap(stage.alpha_arg1, stage.alpha_arg2);
        auto sampler = point;
        if (filter) sampler.min = sampler.mag = rhi::Filter::Linear;
        auto frame = begin(frames); draw(frame, stage, 1.0f / 6, .25f, sampler);
        uint8_t expected[4]{}; reference(stage, kPixels[0], expected);
        if (!execute(backend, frame, frames, err) || !pixel(backend, 320, expected, err)) return false;
    }
    // Clamp/wrap and point/linear select different results without any upload.
    for (unsigned axis = 0; axis < 2; ++axis) for (unsigned wrap = 0; wrap < 2; ++wrap) {
        auto sampler = point;
        if (axis == 0) sampler.u = wrap ? rhi::AddressMode::Wrap : rhi::AddressMode::Clamp;
        else sampler.v = wrap ? rhi::AddressMode::Wrap : rhi::AddressMode::Clamp;
        auto frame = begin(frames);
        draw(frame, select_texture(), axis == 0 ? 7.0f / 6 : 1.0f / 6, axis == 1 ? 1.25f : .25f, sampler);
        const auto index = wrap ? 0u : (axis == 0 ? 2u : 3u);
        if (!execute(backend, frame, frames, err) || !pixel(backend, 320, kPixels[index], err)) return false;
    }
    {
        auto linear = point; linear.min = linear.mag = rhi::Filter::Linear;
        auto frame = begin(frames); draw(frame, select_texture(), 1.0f / 3, .5f, linear);
        uint8_t expected[4]{};
        for (unsigned c = 0; c < 4; ++c)
            expected[c] = static_cast<uint8_t>((unsigned(kPixels[0][c]) + kPixels[1][c] + kPixels[3][c] + kPixels[4][c] + 2) / 4);
        if (!execute(backend, frame, frames, err)) return false;
        uint8_t actual[4]{};
        if (!backend.read_pixel(320, 240, actual, err)) return false;
        sceClibPrintf("GXM bilinear: %u %u %u %u vs %u %u %u %u\n", unsigned(actual[0]), unsigned(actual[1]),
            unsigned(actual[2]), unsigned(actual[3]), unsigned(expected[0]), unsigned(expected[1]), unsigned(expected[2]), unsigned(expected[3]));
        if (!pixel(backend, 320, expected, err)) return false;
    }
    {
        // Qualify POT separately: its native filter had the same mismatch.
        const uint8_t pot[4][4] = {{224,32,80,128},{16,192,48,224},{160,48,208,192},{32,224,128,96}};
        auto linear = point; linear.min = linear.mag = rhi::Filter::Linear;
        auto frame = begin(frames);
        frame.create_texture(101, {rhi::TextureFormat::RGBA8,2,2,1});
        frame.update_texture(101, 0, pot, sizeof pot);
        draw(frame, select_texture(), .5f, .5f, linear, -1, 1, 4, 101);
        frame.destroy_texture(101);
        uint8_t expected[4]{};
        for (unsigned c = 0; c < 4; ++c)
            expected[c] = static_cast<uint8_t>((unsigned(pot[0][c]) + pot[1][c] + pot[2][c] + pot[3][c] + 2) / 4);
        if (!execute(backend, frame, frames, err) || !pixel(backend, 320, expected, err)) return false;
    }
    for (unsigned axis = 0; axis < 2; ++axis) for (unsigned wrap = 0; wrap < 2; ++wrap) {
        auto sampler = point; sampler.min = sampler.mag = rhi::Filter::Linear;
        if (axis == 0) sampler.u = wrap ? rhi::AddressMode::Wrap : rhi::AddressMode::Clamp;
        else sampler.v = wrap ? rhi::AddressMode::Wrap : rhi::AddressMode::Clamp;
        auto frame = begin(frames);
        draw(frame, select_texture(), axis == 0 ? 0 : 1.0f / 6, axis == 1 ? 0 : .25f, sampler);
        uint8_t expected[4]{};
        for (unsigned c = 0; c < 4; ++c)
            expected[c] = wrap ? static_cast<uint8_t>((unsigned(kPixels[0][c]) + kPixels[axis == 0 ? 2 : 3][c] + 1) / 2) : kPixels[0][c];
        if (!execute(backend, frame, frames, err) || !pixel(backend, 320, expected, err)) return false;
    }
    {
        auto sampler = point; sampler.min = sampler.mag = rhi::Filter::Linear;
        auto frame = begin(frames); draw(frame, select_texture(), .25f, .25f, sampler);
        const uint8_t expected[4] = {172,72,72,152};
        if (!execute(backend, frame, frames, err) || !pixel(backend, 320, expected, err)) return false;
    }
    for (unsigned i = 0; i < 100; ++i) {
        auto frame = begin(frames); draw(frame, select_texture(), 1.0f / 6, .25f, point);
        if (!execute(backend, frame, frames, err)) return false;
    }
    if (!pixel(backend, 320, kPixels[0], err)) return false;
    const auto reused = backend.texture_statistics();
    if (reused.uploaded_bytes - start.uploaded_bytes != sizeof kPixels + 16 ||
        reused.initialized_bytes - start.initialized_bytes != 128 ||
        reused.resident_images != 1 || reused.resident_bytes != 64) {
        err = "GXM static texture was copied or reallocated during reuse"; return false;
    }
    // A draw before an update must retain the old revision through fragments.
    const uint8_t green[6][4] = {{0,255,0,255},{0,255,0,255},{0,255,0,255},
        {0,255,0,255},{0,255,0,255},{0,255,0,255}};
    {
        auto frame = begin(frames);
        draw(frame, select_texture(), 1.0f / 6, .25f, point, -1, 0);
        frame.update_texture(kTexture, 0, green, sizeof green);
        draw(frame, select_texture(), 1.0f / 6, .25f, point, 0, 1);
        if (!execute(backend, frame, frames, err) || !backend.poison_completed_geometry(err) ||
            !pixel(backend, 160, kPixels[0], err) || !pixel(backend, 480, green[0], err)) return false;
        if (backend.texture_statistics().copied_images != start.copied_images + 1) {
            err = "GXM same-frame update did not retain its earlier image"; return false;
        }
    }
    // Repeated completed updates exercise cache coherency at reused addresses.
    for (unsigned i = 0; i < 32; ++i) {
        const auto* bytes = (i & 1) ? green : kPixels;
        auto frame = begin(frames); frame.update_texture(kTexture, 0, bytes, sizeof kPixels);
        draw(frame, select_texture(), 1.0f / 6, .25f, point);
        if (!execute(backend, frame, frames, err) || !pixel(backend, 320, bytes[0], err)) return false;
    }
    // Uniforms and sampling survive vertex-only mid-scene stream retirement.
    {
        auto frame = begin(frames);
        for (unsigned i = 0; i < 16; ++i) {
            auto stage = select_texture();
            if (i & 1) { stage.color_op = rhi::StageOp::Modulate; stage.color_arg2 = rhi::StageArg::Diffuse; }
            draw(frame, stage, 1.0f / 6, .25f, point, -1 + float(i) / 8, -1 + float(i + 1) / 8, 4096);
        }
        if (!execute(backend, frame, frames, err) || !backend.poison_completed_geometry(err)) return false;
        for (unsigned i = 0; i < 16; ++i) {
            auto stage = select_texture();
            if (i & 1) { stage.color_op = rhi::StageOp::Modulate; stage.color_arg2 = rhi::StageArg::Diffuse; }
            uint8_t expected[4]{}; reference(stage, green[0], expected);
            if (!pixel(backend, i * 40 + 20, expected, err)) return false;
        }
    }
    // Preflight a 129-image live set. Failure must submit/copy nothing.
    const auto before = backend.texture_statistics();
    uint8_t before_pixel[4]{}, after_pixel[4]{};
    if (!backend.read_pixel(320, 240, before_pixel, err)) return false;
    auto rejected = begin(frames);
    for (unsigned i = 0; i < 128; ++i) rejected.create_texture(200 + i, {rhi::TextureFormat::RGBA8,1,1,1});
    rejected.end_pass(); rejected.present();
    if (backend.execute(rejected, err) || err != "GXM texture image or byte budget exhausted") {
        err = "GXM texture budget did not reject atomically"; return false;
    }
    const auto after = backend.texture_statistics();
    if (after.uploaded_bytes != before.uploaded_bytes || after.initialized_bytes != before.initialized_bytes ||
        after.resident_images != before.resident_images || !backend.read_pixel(320,240,after_pixel,err)) {
        err = "GXM rejected texture frame changed live resources"; return false;
    }
    if (std::memcmp(before_pixel, after_pixel, 4)) { err = "GXM rejected texture frame changed pixels"; return false; }
    auto final = begin(frames); draw(final, select_texture(), 1.0f / 6, .25f, point);
    final.destroy_texture(kTexture);
    if (!execute(backend, final, frames, err) || !pixel(backend, 320, green[0], err)) return false;
    auto retired = begin(frames);
    if (!execute(backend, retired, frames, err) || backend.texture_statistics().resident_images != 0) {
        err = "GXM destroyed texture was not retired at fragment completion"; return false;
    }
    if(!compressed_checks(backend,frames,err)) return false;
    sceClibPrintf("GXM textures PASS: NPOT pitch, RGBA, 40 RGB/alpha references, filters/addressing, 100 static reuses, updates, COW, mid-scene uniforms and budget recovery; %u frames\n", frames);
    return true;
}
