// The libgxm recording shim: SceGxmTexture initialization, setters and getters (plan Task 25; spec M17-D8).
//
// SceGxmTexture is four control words with documented bit fields (the SDK header). The shim stores its state in those
// fields so a copy of the struct keeps its meaning, as the real one does: the type in `type`, the format in
// `base_format`, `swizzle_format` and `format0` (the masks SCE_GXM_TEXTURE_BASE_FORMAT_MASK = 0x9f000000 and 0x7000),
// the size as power-of-two exponents for swizzled and cube textures and as size - 1 for the others. The data and palette
// pointers do not fit the fields on a 64-bit host, so they are stored as small ids (intern_pointer). The ranges and error
// codes follow Sony's gxm/texture.h; a rule it states without a code returns SCE_GXM_ERROR_INVALID_VALUE.
#include <algorithm>

#include "gxm_shim_internal.h"

namespace shim {
namespace {
constexpr unsigned kMaxSide = 4096;       // "The width of the texture (1..4096)"
constexpr unsigned kMaxMipCount = 13;     // "The number of mipmaps in the texture (0..13)"
constexpr unsigned kTileSide = SCE_GXM_TILE_SIZEX;   // tiled textures are made of 32x32 tiles
constexpr unsigned kPaletteAlignment = SCE_GXM_PALETTE_ALIGNMENT;
constexpr unsigned kFormatBaseMask = 0x9f000000u;   // SCE_GXM_TEXTURE_BASE_FORMAT_MASK (Sony's gxm/defs.h)
constexpr unsigned kFormatSwizzleMask = 0x7000u;

unsigned type_bits(SceGxmTextureType type) { return unsigned(type) >> 29; }
SceGxmTextureType type_of(const SceGxmTexture* texture) { return SceGxmTextureType(unsigned(texture->generic2.type) << 29); }

bool is_pot(unsigned value) { return value != 0 && (value & (value - 1)) == 0; }
unsigned log2_of(unsigned value) {
    unsigned exponent = 0;
    while ((1u << exponent) < value) ++exponent;
    return exponent;
}

bool pot_layout(SceGxmTextureType type) { return type == SCE_GXM_TEXTURE_SWIZZLED || type == SCE_GXM_TEXTURE_CUBE; }
bool strided(SceGxmTextureType type) { return type == SCE_GXM_TEXTURE_LINEAR_STRIDED; }

bool is_yuv(SceGxmTextureFormat format) {
    const unsigned base = unsigned(format) & kFormatBaseMask;
    return base == unsigned(SCE_GXM_TEXTURE_BASE_FORMAT_YUV420P2) || base == unsigned(SCE_GXM_TEXTURE_BASE_FORMAT_YUV420P3) ||
           base == unsigned(SCE_GXM_TEXTURE_BASE_FORMAT_YUV422);
}

bool is_palettized(const SceGxmTexture* texture) {
    const unsigned base = unsigned(texture->generic2.base_format) << 24 | (unsigned(texture->generic.format0) << 31);
    return base == unsigned(SCE_GXM_TEXTURE_BASE_FORMAT_P4) || base == unsigned(SCE_GXM_TEXTURE_BASE_FORMAT_P8);
}

void store_format(SceGxmTexture* texture, SceGxmTextureFormat format) {
    texture->generic2.base_format = (unsigned(format) >> 24) & 0x1F;
    texture->generic.format0 = unsigned(format) >> 31;
    texture->swizzle_format = (unsigned(format) & kFormatSwizzleMask) >> 12;
}

void store_size(SceGxmTexture* texture, SceGxmTextureType type, unsigned width, unsigned height) {
    if (pot_layout(type)) {
        texture->swizzled_cube.width_pot = log2_of(width);
        texture->swizzled_cube.height_pot = log2_of(height);
    } else {
        texture->generic2.width = width - 1;
        texture->generic2.height = height - 1;
    }
}

int init_texture(SceGxmTexture* texture, const void* data, SceGxmTextureFormat format, unsigned width, unsigned height,
                 unsigned mip_count, SceGxmTextureType type) {
    if (!texture) return SCE_GXM_ERROR_INVALID_POINTER;
    if (reinterpret_cast<uintptr_t>(data) % 4 != 0) return SCE_GXM_ERROR_INVALID_ALIGNMENT;
    if (width == 0 || height == 0 || width > kMaxSide || height > kMaxSide || mip_count > kMaxMipCount)
        return SCE_GXM_ERROR_INVALID_VALUE;
    if (is_yuv(format)) return SCE_GXM_ERROR_UNSUPPORTED;
    if (pot_layout(type) && (!is_pot(width) || !is_pot(height))) return SCE_GXM_ERROR_INVALID_VALUE;
    if (type == SCE_GXM_TEXTURE_CUBE && width != height) return SCE_GXM_ERROR_INVALID_VALUE;
    if (type == SCE_GXM_TEXTURE_TILED && (width % kTileSide != 0 || height % kTileSide != 0)) return SCE_GXM_ERROR_INVALID_VALUE;
    std::memset(texture, 0, sizeof(*texture));
    texture->generic2.type = type_bits(type);
    store_format(texture, format);
    store_size(texture, type, width, height);
    if (!strided(type)) texture->generic.mip_count = mip_count == 0 ? 0 : mip_count - 1;
    texture->data_addr = intern_pointer(data);
    return SCE_OK;
}
}  // namespace

namespace behavior {

int sceGxmTextureInitSwizzled(SceGxmTexture* texture, const void* data, SceGxmTextureFormat format, unsigned int width,
                              unsigned int height, unsigned int mip_count) {
    std::lock_guard<std::recursive_mutex> lock(mutex());
    return init_texture(texture, data, format, width, height, mip_count, SCE_GXM_TEXTURE_SWIZZLED);
}

int sceGxmTextureInitSwizzledArbitrary(SceGxmTexture* texture, const void* data, SceGxmTextureFormat format,
                                       unsigned int width, unsigned int height, unsigned int mip_count) {
    std::lock_guard<std::recursive_mutex> lock(mutex());
    return init_texture(texture, data, format, width, height, mip_count, SCE_GXM_TEXTURE_SWIZZLED_ARBITRARY);
}

int sceGxmTextureInitLinear(SceGxmTexture* texture, const void* data, SceGxmTextureFormat format, unsigned int width,
                            unsigned int height, unsigned int mip_count) {
    std::lock_guard<std::recursive_mutex> lock(mutex());
    return init_texture(texture, data, format, width, height, mip_count, SCE_GXM_TEXTURE_LINEAR);
}

int sceGxmTextureInitLinearStrided(SceGxmTexture* texture, const void* data, SceGxmTextureFormat format, unsigned int width,
                                   unsigned int height, unsigned int byte_stride) {
    std::lock_guard<std::recursive_mutex> lock(mutex());
    if (byte_stride % 4 != 0 || byte_stride == 0) return SCE_GXM_ERROR_INVALID_ALIGNMENT;   // "The stride was not correctly aligned"
    const int result = init_texture(texture, data, format, width, height, 0, SCE_GXM_TEXTURE_LINEAR_STRIDED);
    if (result != SCE_OK) return result;
    const unsigned stored = byte_stride / 4 - 1;
    if (stored >= (1u << 15)) {
        std::memset(texture, 0, sizeof(*texture));
        return SCE_GXM_ERROR_INVALID_VALUE;
    }
    texture->linear_strided.stride_low = stored & 7;
    texture->linear_strided.stride = (stored >> 3) & 0x3FF;
    texture->linear_strided.stride_ext = stored >> 13;
    return SCE_OK;
}

int sceGxmTextureInitTiled(SceGxmTexture* texture, const void* data, SceGxmTextureFormat format, unsigned int width,
                           unsigned int height, unsigned int mip_count) {
    std::lock_guard<std::recursive_mutex> lock(mutex());
    return init_texture(texture, data, format, width, height, mip_count, SCE_GXM_TEXTURE_TILED);
}

int sceGxmTextureInitCube(SceGxmTexture* texture, const void* data, SceGxmTextureFormat format, unsigned int width,
                          unsigned int height, unsigned int mip_count) {
    std::lock_guard<std::recursive_mutex> lock(mutex());
    return init_texture(texture, data, format, width, height, mip_count, SCE_GXM_TEXTURE_CUBE);
}

SceGxmTextureType sceGxmTextureGetType(const SceGxmTexture* texture) {
    return texture ? type_of(texture) : SCE_GXM_TEXTURE_SWIZZLED;
}

int sceGxmTextureValidate(const SceGxmTexture* texture) {
    std::lock_guard<std::recursive_mutex> lock(mutex());
    if (!texture) return SCE_GXM_ERROR_INVALID_POINTER;
    if (texture->data_addr == 0) return SCE_GXM_ERROR_INVALID_TEXTURE_DATA_POINTER;
    if (is_palettized(texture) && texture->palette_addr == 0) return SCE_GXM_ERROR_INVALID_TEXTURE_PALETTE_POINTER;
    return SCE_OK;
}

int sceGxmTextureSetMinFilter(SceGxmTexture* texture, SceGxmTextureFilter filter) {
    if (!texture) return SCE_GXM_ERROR_INVALID_POINTER;
    if (strided(type_of(texture)) || unsigned(filter) > 3) return SCE_GXM_ERROR_INVALID_VALUE;   // a strided texture has one filter
    texture->generic.min_filter = unsigned(filter);
    return SCE_OK;
}

SceGxmTextureFilter sceGxmTextureGetMinFilter(const SceGxmTexture* texture) {
    if (!texture) return SCE_GXM_TEXTURE_FILTER_POINT;
    const unsigned value = strided(type_of(texture)) ? unsigned(texture->linear_strided.mag_filter) : unsigned(texture->generic.min_filter);
    return SceGxmTextureFilter(value);
}

int sceGxmTextureSetMagFilter(SceGxmTexture* texture, SceGxmTextureFilter filter) {
    if (!texture) return SCE_GXM_ERROR_INVALID_POINTER;
    if (filter != SCE_GXM_TEXTURE_FILTER_POINT && filter != SCE_GXM_TEXTURE_FILTER_LINEAR) return SCE_GXM_ERROR_INVALID_VALUE;
    texture->generic.mag_filter = unsigned(filter);
    return SCE_OK;
}

SceGxmTextureFilter sceGxmTextureGetMagFilter(const SceGxmTexture* texture) {
    return texture ? SceGxmTextureFilter(unsigned(texture->generic.mag_filter)) : SCE_GXM_TEXTURE_FILTER_POINT;
}

int sceGxmTextureSetMipFilter(SceGxmTexture* texture, SceGxmTextureMipFilter filter) {
    if (!texture) return SCE_GXM_ERROR_INVALID_POINTER;
    if (strided(type_of(texture))) return SCE_GXM_ERROR_INVALID_VALUE;
    if (filter != SCE_GXM_TEXTURE_MIP_FILTER_DISABLED && filter != SCE_GXM_TEXTURE_MIP_FILTER_ENABLED)
        return SCE_GXM_ERROR_INVALID_VALUE;
    texture->generic.mip_filter = filter == SCE_GXM_TEXTURE_MIP_FILTER_ENABLED ? 1 : 0;
    return SCE_OK;
}

SceGxmTextureMipFilter sceGxmTextureGetMipFilter(const SceGxmTexture* texture) {
    return texture && !strided(type_of(texture)) && texture->generic.mip_filter ? SCE_GXM_TEXTURE_MIP_FILTER_ENABLED
                                                                                 : SCE_GXM_TEXTURE_MIP_FILTER_DISABLED;
}

int sceGxmTextureSetUAddrMode(SceGxmTexture* texture, SceGxmTextureAddrMode mode) {
    if (!texture) return SCE_GXM_ERROR_INVALID_POINTER;
    if (unsigned(mode) > 7) return SCE_GXM_ERROR_INVALID_VALUE;
    texture->generic.uaddr_mode = unsigned(mode);
    return SCE_OK;
}

SceGxmTextureAddrMode sceGxmTextureGetUAddrMode(const SceGxmTexture* texture) {
    return texture ? SceGxmTextureAddrMode(unsigned(texture->generic.uaddr_mode)) : SCE_GXM_TEXTURE_ADDR_REPEAT;
}

int sceGxmTextureSetVAddrMode(SceGxmTexture* texture, SceGxmTextureAddrMode mode) {
    if (!texture) return SCE_GXM_ERROR_INVALID_POINTER;
    if (unsigned(mode) > 7) return SCE_GXM_ERROR_INVALID_VALUE;
    texture->generic.vaddr_mode = unsigned(mode);
    return SCE_OK;
}

SceGxmTextureAddrMode sceGxmTextureGetVAddrMode(const SceGxmTexture* texture) {
    return texture ? SceGxmTextureAddrMode(unsigned(texture->generic.vaddr_mode)) : SCE_GXM_TEXTURE_ADDR_REPEAT;
}

int sceGxmTextureSetFormat(SceGxmTexture* texture, SceGxmTextureFormat format) {
    if (!texture) return SCE_GXM_ERROR_INVALID_POINTER;
    if (is_yuv(format)) return SCE_GXM_ERROR_UNSUPPORTED;
    store_format(texture, format);
    return SCE_OK;
}

SceGxmTextureFormat sceGxmTextureGetFormat(const SceGxmTexture* texture) {
    if (!texture) return SceGxmTextureFormat(0);
    return SceGxmTextureFormat((unsigned(texture->generic.format0) << 31) | (unsigned(texture->generic2.base_format) << 24) |
                               (unsigned(texture->swizzle_format) << 12));
}

int sceGxmTextureSetLodBias(SceGxmTexture* texture, unsigned int bias) {
    if (!texture) return SCE_GXM_ERROR_INVALID_POINTER;
    if (strided(type_of(texture)) || bias > 63) return SCE_GXM_ERROR_INVALID_VALUE;
    texture->generic.lod_bias = bias;
    return SCE_OK;
}

unsigned int sceGxmTextureGetLodBias(const SceGxmTexture* texture) {
    return texture && !strided(type_of(texture)) ? unsigned(texture->generic.lod_bias) : 0;
}

int sceGxmTextureSetStride(SceGxmTexture* texture, unsigned int byte_stride) {
    if (!texture) return SCE_GXM_ERROR_INVALID_POINTER;
    if (!strided(type_of(texture))) return SCE_GXM_ERROR_INVALID_VALUE;
    if (byte_stride % 4 != 0 || byte_stride == 0) return SCE_GXM_ERROR_INVALID_ALIGNMENT;
    const unsigned stored = byte_stride / 4 - 1;
    if (stored >= (1u << 15)) return SCE_GXM_ERROR_INVALID_VALUE;
    texture->linear_strided.stride_low = stored & 7;
    texture->linear_strided.stride = (stored >> 3) & 0x3FF;
    texture->linear_strided.stride_ext = stored >> 13;
    return SCE_OK;
}

unsigned int sceGxmTextureGetStride(const SceGxmTexture* texture) {
    if (!texture || !strided(type_of(texture))) return 0;
    const unsigned stored = unsigned(texture->linear_strided.stride_low) | (unsigned(texture->linear_strided.stride) << 3) |
                            (unsigned(texture->linear_strided.stride_ext) << 13);
    return (stored + 1) * 4;
}

int sceGxmTextureSetWidth(SceGxmTexture* texture, unsigned int width) {
    if (!texture) return SCE_GXM_ERROR_INVALID_POINTER;
    const SceGxmTextureType type = type_of(texture);
    if (width == 0 || width > kMaxSide) return SCE_GXM_ERROR_INVALID_VALUE;
    if (pot_layout(type)) {
        if (!is_pot(width)) return SCE_GXM_ERROR_INVALID_ALIGNMENT;   // Sony's gxm/texture.h, sceGxmTextureSetWidth
        texture->swizzled_cube.width_pot = log2_of(width);
    } else {
        texture->generic2.width = width - 1;
    }
    return SCE_OK;
}

unsigned int sceGxmTextureGetWidth(const SceGxmTexture* texture) {
    if (!texture) return 0;
    return pot_layout(type_of(texture)) ? 1u << texture->swizzled_cube.width_pot : unsigned(texture->generic2.width) + 1;
}

int sceGxmTextureSetHeight(SceGxmTexture* texture, unsigned int height) {
    if (!texture) return SCE_GXM_ERROR_INVALID_POINTER;
    const SceGxmTextureType type = type_of(texture);
    if (height == 0 || height > kMaxSide) return SCE_GXM_ERROR_INVALID_VALUE;
    if (pot_layout(type)) {
        if (!is_pot(height)) return SCE_GXM_ERROR_INVALID_ALIGNMENT;
        texture->swizzled_cube.height_pot = log2_of(height);
    } else {
        texture->generic2.height = height - 1;
    }
    return SCE_OK;
}

unsigned int sceGxmTextureGetHeight(const SceGxmTexture* texture) {
    if (!texture) return 0;
    return pot_layout(type_of(texture)) ? 1u << texture->swizzled_cube.height_pot : unsigned(texture->generic2.height) + 1;
}

int sceGxmTextureSetData(SceGxmTexture* texture, const void* data) {
    std::lock_guard<std::recursive_mutex> lock(mutex());
    if (!texture) return SCE_GXM_ERROR_INVALID_POINTER;
    if (reinterpret_cast<uintptr_t>(data) % 4 != 0) return SCE_GXM_ERROR_INVALID_ALIGNMENT;
    texture->data_addr = intern_pointer(data);
    return SCE_OK;
}

void* sceGxmTextureGetData(const SceGxmTexture* texture) {
    std::lock_guard<std::recursive_mutex> lock(mutex());
    return texture ? const_cast<void*>(interned_pointer(texture->data_addr)) : nullptr;
}

int sceGxmTextureSetMipmapCount(SceGxmTexture* texture, unsigned int mip_count) {
    if (!texture) return SCE_GXM_ERROR_INVALID_POINTER;
    if (strided(type_of(texture)) || mip_count > kMaxMipCount) return SCE_GXM_ERROR_INVALID_VALUE;
    texture->generic.mip_count = mip_count == 0 ? 0 : mip_count - 1;
    return SCE_OK;
}

unsigned int sceGxmTextureGetMipmapCount(const SceGxmTexture* texture) {
    return texture && !strided(type_of(texture)) ? unsigned(texture->generic.mip_count) + 1 : 1;
}

int sceGxmTextureSetPalette(SceGxmTexture* texture, const void* palette) {
    std::lock_guard<std::recursive_mutex> lock(mutex());
    if (!texture) return SCE_GXM_ERROR_INVALID_POINTER;
    if (reinterpret_cast<uintptr_t>(palette) % kPaletteAlignment != 0) return SCE_GXM_ERROR_INVALID_ALIGNMENT;
    texture->palette_addr = intern_pointer(palette);
    return SCE_OK;
}

void* sceGxmTextureGetPalette(const SceGxmTexture* texture) {
    std::lock_guard<std::recursive_mutex> lock(mutex());
    return texture ? const_cast<void*>(interned_pointer(texture->palette_addr)) : nullptr;
}

SceGxmTextureGammaMode sceGxmTextureGetGammaMode(const SceGxmTexture* texture) {
    if (!texture) return SCE_GXM_TEXTURE_GAMMA_NONE;
    return SceGxmTextureGammaMode(unsigned(texture->generic.gamma_mode) << 27);
}

int sceGxmTextureSetGammaMode(SceGxmTexture* texture, SceGxmTextureGammaMode mode) {
    if (!texture) return SCE_GXM_ERROR_INVALID_POINTER;
    if ((unsigned(mode) & ~0x18000000u) != 0) return SCE_GXM_ERROR_INVALID_VALUE;
    texture->generic.gamma_mode = unsigned(mode) >> 27;
    return SCE_OK;
}

}  // namespace behavior
}  // namespace shim
