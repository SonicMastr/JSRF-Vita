#include "texture_heap.h"
#include "../texture_table.h"
#include <algorithm>
#include <cstring>
#include <utility>

namespace rhi::gxm {
std::string texture_budget_error(const GxmTextureBudget& budget) {
    // M16-D8 qualification bounds; CDRAM MemBlocks use 256 KiB alignment
    // (SDK graphics 3.2 and installed sysmem.h, as in MappedMemory).
    if (!budget.bytes || budget.bytes>(32u<<20) || budget.bytes% (256u<<10) ||
        !budget.images || budget.images>512)
        return "GXM texture budget requires aligned 256 KiB..32 MiB and 1..512 images";
    return {};
}
bool texture_plan_fits(const TexturePlan& plan, uint32_t capacity) {
    const auto fits=[capacity](const TextureImage& image) {
        return image.bytes && image.offset<=capacity && image.bytes<=capacity-image.offset;
    };
    for (const auto& write:plan.writes) {
        if (!fits(write.image)) return false;
        if (write.copy_source && (*write.copy_source>capacity || write.image.bytes>capacity-*write.copy_source))
            return false;
    }
    for (const auto& draw:plan.draws) for (const auto& image:draw)
        if (image && !fits(*image)) return false;
    for (const auto& pass:plan.passes)
        if ((pass.color && !fits(*pass.color)) || (pass.depth && !fits(*pass.depth))) return false;
    return true;
}
namespace {
uint32_t padded_extent(uint32_t value) {
    uint32_t result=1;
    while (result<value) result*=2;
    return result;
}
uint32_t block_address(uint32_t x, uint32_t y, uint32_t width, uint32_t height) {
    // SDK sce_texture_core common/swizzle.cpp: Morton order takes Y's bit
    // first, then X's, and packs remaining bits of a rectangular extent.
    uint32_t result=0, output_bit=1;
    for (uint32_t bit=1; bit<width || bit<height; bit*=2) {
        if (bit<height) { if (y&bit) result|=output_bit; output_bit*=2; }
        if (bit<width) { if (x&bit) result|=output_bit; output_bit*=2; }
    }
    return result;
}
void copy_block(const uint8_t* source, uint8_t* destination, uint32_t bytes) {
    if (bytes==8) { std::memcpy(destination,source,8); return; }
    // M16-D8 / device BC v1: UBC2 ascending endpoints select the three-color palette,
    // unlike BC2's mandatory four colors. Preserve DXT3 exactly by exchanging
    // endpoints and XORing selector bit zero (0<->1, 2<->3). Equal endpoints
    // make all four BC2 colors identical, so select color zero for every texel.
    // Alpha is independent and unchanged. Only encoded bytes cross to CDRAM.
    const uint16_t first=uint16_t(source[8])|uint16_t(uint16_t(source[9])<<8);
    const uint16_t second=uint16_t(source[10])|uint16_t(uint16_t(source[11])<<8);
    if (first>second) { std::memcpy(destination,source,16); return; }
    uint8_t color[8]; std::memcpy(color,source+8,8);
    if (first==second) std::memset(color+4,0,4);
    else {
        std::swap(color[0],color[2]); std::swap(color[1],color[3]);
        for (unsigned i=4;i<8;++i) color[i]^=0x55;
    }
    std::memcpy(destination,source,8); std::memcpy(destination+8,color,8);
}
}
bool compressed_texture(TextureFormat format) {
    return format==TextureFormat::BC1 || format==TextureFormat::BC2;
}
bool valid_texture_desc(const TextureDesc& desc) {
    if (!desc.width || !desc.height || desc.width>4096 || desc.height>4096 || !desc.mip_levels) return false;
    uint32_t levels=1;
    for(uint32_t extent=std::max(desc.width,desc.height);extent>1;extent/=2) ++levels;
    if(desc.mip_levels>levels) return false;
    if (desc.usage==TextureUsage::Sampled) return desc.format==TextureFormat::RGBA8 || compressed_texture(desc.format);
    if(desc.mip_levels!=1) return false;
    if (desc.usage==TextureUsage::ColorTarget) return desc.format==TextureFormat::RGBA8;
    return desc.usage==TextureUsage::DepthTarget && desc.format==TextureFormat::D24S8;
}
TextureMipLayout texture_mip_layout(const TextureDesc& desc, uint32_t mip) {
    // SDK sce_texture_core/common/gxt_util.cpp: derive mip backing from the
    // enclosing base extents, not independently rounded logical mip sizes.
    // UBC levels bottom out at one block; linear RGBA keeps an eight-pixel pitch.
    const bool compressed=compressed_texture(desc.format);
    const uint32_t minimum=compressed?4:1;
    uint32_t width=compressed || desc.mip_levels>1?padded_extent(desc.width):desc.width;
    uint32_t height=compressed || desc.mip_levels>1?padded_extent(desc.height):desc.height;
    uint32_t offset=0;
    for(uint32_t level=0;;++level) {
        width=std::max(width,minimum); height=std::max(height,minimum);
        const uint32_t row=compressed?(width/4)*(desc.format==TextureFormat::BC1?8:16):((width+7)&~7u)*4;
        const uint32_t bytes=row*(compressed?height/4:height);
        if(level==mip) return {offset,row,bytes,compressed?width:row/4,height};
        offset+=bytes; width=std::max(width/2,minimum); height=std::max(height/2,minimum);
    }
}
void copy_texture_pixels(const TextureImage& image, const void* source, void* destination, uint32_t mip) {
    const auto* src=static_cast<const uint8_t*>(source);
    const auto level=texture_mip_layout(image.desc,mip);
    auto* dst=static_cast<uint8_t*>(destination)+level.offset;
    const uint32_t logical_width=std::max(image.desc.width>>mip,1u);
    const uint32_t logical_height=std::max(image.desc.height>>mip,1u);
    if (!compressed_texture(image.desc.format)) {
        const uint32_t row=logical_width*4;
        if (row==level.row_bytes) std::memcpy(dst,src,size_t(row)*logical_height);
        else for (uint32_t y=0;y<logical_height;++y)
            std::memcpy(dst+size_t(y)*level.row_bytes,src+size_t(y)*row,row);
        return;
    }
    // SDK gxt_util.cpp: UBC blocks are 4x4, retain their encoded bytes and
    // swizzle the block grid, padded to power-of-two extents. Compute column
    // addresses once per dirty upload, not once per block or sampled draw.
    const uint32_t block_bytes=image.desc.format==TextureFormat::BC1?8:16;
    const uint32_t columns=(logical_width+3)/4, rows=(logical_height+3)/4;
    const uint32_t width=level.storage_width/4, height=level.storage_height/4;
    std::vector<uint32_t> column_offsets(columns);
    for (uint32_t x=0;x<columns;++x) column_offsets[x]=block_address(x,0,width,height);
    for (uint32_t y=0;y<rows;++y) {
        const auto row=block_address(0,y,width,height);
        for (uint32_t x=0;x<columns;++x)
            copy_block(src+(size_t(y)*columns+x)*block_bytes,
                dst+size_t(row|column_offsets[x])*block_bytes,block_bytes);
    }
}
uint32_t initialize_texture_revision(const TextureWrite& write, void* pool) {
    auto* bytes=static_cast<uint8_t*>(pool);
    auto* destination=bytes+write.image.offset;
    if(!write.copy_source) {
        std::memset(destination,0,write.image.bytes);
        return 0;
    }
    // The replaced level is a whole upload. Avoid copying its old bytes or
    // zeroing preserved levels: only two contiguous unchanged ranges cross
    // CDRAM. The old sampled image remains pinned until fragments complete.
    const auto level=texture_mip_layout(write.image.desc,write.replaced_mip);
    const auto* source=bytes+*write.copy_source;
    std::memcpy(destination,source,level.offset);
    std::memset(destination+level.offset,0,level.bytes);
    const uint32_t end=level.offset+level.bytes;
    std::memcpy(destination+end,source+end,write.image.bytes-end);
    return write.image.bytes-level.bytes;
}
bool manual_texture_filter(const Sampler& sampler) {
    return sampler.min==Filter::Linear || sampler.mag==Filter::Linear ||
        sampler.u==AddressMode::Mirror || sampler.v==AddressMode::Mirror ||
        sampler.lod_bias!=0 || (sampler.mipmaps && sampler.mip==Filter::Linear);
}
TextureSampling texture_sampling(const TextureDesc& desc, const Sampler& sampler) {
    return {{float(desc.width),float(desc.height),manual_texture_filter(sampler)?1.0f:0.0f,1.0f},
        {sampler.min==Filter::Linear?1.0f:0.0f,sampler.mag==Filter::Linear?1.0f:0.0f,
            sampler.mip==Filter::Linear?1.0f:0.0f,sampler.mipmaps?float(desc.mip_levels-1):0.0f},
        {float(sampler.u),float(sampler.v),sampler.lod_bias,sampler.mipmaps?1.0f:0.0f}};
}
TextureImage* TextureHeap::find(uint32_t offset) {
    const auto image = std::find_if(images_.begin(), images_.end(), [offset](const TextureImage& value) {
        return value.offset == offset;
    });
    return image == images_.end() ? nullptr : &*image;
}
std::optional<TextureImage> TextureHeap::allocate(TextureId id, const TextureDesc& desc) {
    if (images_.size() >= image_limit_) return std::nullopt;
    // SDK sceGxmTextureInitLinear: implicit row stride aligns width to eight
    // pixels; RGBA8 is four bytes/pixel. Surface and sampled views share this
    // pitch. DF32/S8 uses a 32-sample pitch (SDK surface.h / defs.h), with
    // conservative full border-tile backing for partial renders (M16-D8).
    const bool depth = desc.usage == TextureUsage::DepthTarget;
    const auto first=texture_mip_layout(desc,0);
    const auto last=texture_mip_layout(desc,desc.mip_levels-1);
    const uint32_t row_bytes=depth?((desc.width+31)&~31u)*4:first.row_bytes;
    const uint64_t plane_bytes=depth?uint64_t(row_bytes)*((desc.height+31)&~31u):last.offset+last.bytes;
    // A singleton BC1 block is eight bytes, but each subsequent image base
    // must still satisfy SDK SCE_GXM_TEXTURE_ALIGNMENT (16 bytes).
    const uint64_t bytes = ((depth ? plane_bytes + plane_bytes / 4 : plane_bytes)+15)&~uint64_t(15);
    if (bytes > capacity_) return std::nullopt;
    uint32_t offset = 0;
    auto position = images_.begin();
    for (; position != images_.end(); ++position) {
        if (uint64_t(offset) + bytes <= position->offset) break;
        offset = position->offset + position->bytes;
    }
    if (uint64_t(offset) + bytes > capacity_) return std::nullopt;
    TextureImage image{id, desc, offset, row_bytes, static_cast<uint32_t>(bytes), 0, true};
    if (depth) image.stencil_offset = static_cast<uint32_t>(plane_bytes);
    images_.insert(position, image);
    if (census_peaks_) {
        peak_bytes_ = std::max(peak_bytes_, resident_bytes());
        peak_extent_ = std::max(peak_extent_, offset + image.bytes);
        peak_images_ = std::max(peak_images_, images_.size());
    }
    return image;
}
void TextureHeap::retire(uint64_t completed) {
    completed_ = std::max(completed_, std::min(completed, serial_));
    images_.erase(std::remove_if(images_.begin(), images_.end(), [this](const TextureImage& image) {
        return !image.current && image.last_fragment <= completed_;
    }), images_.end());
}
uint32_t TextureHeap::resident_bytes() const {
    uint32_t bytes = 0;
    for (const auto& image : images_) bytes += image.bytes;
    return bytes;
}

bool TextureHeap::prepare(const FrameList& frame, uint64_t serial, uint64_t completed,
                          TexturePlan& out, std::string& err, TextureFailure* failure) {
    out = {}; err.clear();
    if (failure) *failure = TextureFailure::Invalid;
    if (serial <= serial_ || serial <= completed || completed < completed_) {
        err = "GXM texture invalid fragment epoch"; return false;
    }
    if (auto problem = validate(frame); !problem.empty()) { err = std::move(problem); return false; }
    auto next = *this;
    next.retire(completed);
    if (auto problem = detail::apply_texture_commands(frame, next.table_); !problem.empty()) {
        err = std::move(problem); return false;
    }
    TexturePlan proposed;
    proposed.draws.reserve(frame.draws().size());
    proposed.passes.reserve(frame.pass_count());
    size_t creates = 0, updates = 0, destroys = 0, draws = 0, passes = 0;
    for (const auto command : frame.commands()) {
        if (command == Command::CreateTexture) {
            const auto& create = frame.texture_creates()[creates++];
            const auto& desc = create.desc;
            if (!valid_texture_desc(desc)) {
                err = "GXM image requires valid RGBA8/BC1/BC2 sampled mips or RGBA8/D24S8 target level zero within 4096x4096"; return false;
            }
            const auto image = next.allocate(create.id, desc);
            if (!image) {
                if (failure) *failure = TextureFailure::BudgetExceeded;
                err = "GXM texture image or byte budget exhausted"; return false;
            }
            next.current_[create.id] = image->offset;
            // Target images are initialized by GPU attachment clears. They
            // must not be filled or uploaded by the CPU before each pass.
            if (desc.usage == TextureUsage::Sampled) proposed.writes.push_back({*image, std::nullopt});
        } else if (command == Command::BeginPass) {
            const auto target = frame.pass_target(passes++);
            TexturePass pass;
            for (unsigned attachment = 0; attachment < 2; ++attachment) {
                const auto id = attachment ? target.depth : target.color;
                if (!id) continue;
                auto* image = next.find(next.current_.at(id));
                // Even an empty/clear-only pass references these bytes. Pin
                // before a later destroy can make the hole reusable.
                image->last_fragment = serial;
                (attachment ? pass.depth : pass.color) = *image;
            }
            proposed.passes.push_back(pass);
        } else if (command == Command::UpdateTexture) {
            const auto index = updates++;
            const auto& update = frame.texture_updates()[index];
            auto* image = next.find(next.current_.at(update.id));
            if (image->last_fragment > next.completed_) {
                const auto desc = image->desc;
                const auto previous_offset=image->offset;
                image->current = false;
                const auto replacement = next.allocate(update.id, desc);
                if (!replacement) {
                    if (failure) *failure = TextureFailure::BudgetExceeded;
                    err = "GXM texture copy-on-write budget exhausted"; return false;
                }
                next.current_[update.id] = replacement->offset;
                TextureWrite initialize{*replacement,std::nullopt,true};
                if(desc.mip_levels>1) {
                    initialize.copy_source=previous_offset;
                    initialize.replaced_mip=update.mip;
                }
                proposed.writes.push_back(initialize);
                image = next.find(replacement->offset);
            }
            proposed.writes.push_back({*image, index});
        } else if (command == Command::DestroyTexture) {
            const auto id = frame.texture_destroys()[destroys++];
            next.find(next.current_.at(id))->current = false;
            next.current_.erase(id);
            next.retire(completed);
        } else if (command == Command::Draw) {
            const auto& draw = frame.draws()[draws++];
            TextureDraw textures{};
            for (unsigned slot = 0; slot < textures.size(); ++slot) if (program_reads_texture(draw.program, int(slot))) {
                auto* image = next.find(next.current_.at(draw.textures[slot].texture));
                image->last_fragment = serial;
                textures[slot] = *image;
            }
            proposed.draws.push_back(textures);
        }
    }
    next.serial_ = serial;
    *this = std::move(next);
    out = std::move(proposed);
    if (failure) *failure = TextureFailure::None;
    return true;
}
} // namespace rhi::gxm
