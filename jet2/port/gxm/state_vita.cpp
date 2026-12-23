// The values state.cpp computes are libgxm's: checked here against VitaSDK's psp2/gxm.h, where the PC build cannot.
#include <psp2/gxm.h>

#include "gpu.h"
#include "gxm_calls.h"

namespace jet2::gxm {
namespace {

using namespace value;

// gpu.h's compare functions are numbered 0 (never) to 7 (always), and both of libgxm's encodings shift that number.
static_assert(kDepthFuncNever == SCE_GXM_DEPTH_FUNC_NEVER, "depth never");
static_assert(kDepthFuncLess == SCE_GXM_DEPTH_FUNC_LESS, "depth less");
static_assert(kDepthFuncAlways == SCE_GXM_DEPTH_FUNC_ALWAYS, "depth always");
static_assert(2u << kDepthFuncShift == SCE_GXM_DEPTH_FUNC_EQUAL, "depth equal");
static_assert(3u << kDepthFuncShift == SCE_GXM_DEPTH_FUNC_LESS_EQUAL, "depth less or equal");
static_assert(4u << kDepthFuncShift == SCE_GXM_DEPTH_FUNC_GREATER, "depth greater");
static_assert(5u << kDepthFuncShift == SCE_GXM_DEPTH_FUNC_NOT_EQUAL, "depth not equal");
static_assert(6u << kDepthFuncShift == SCE_GXM_DEPTH_FUNC_GREATER_EQUAL, "depth greater or equal");
static_assert(kStencilFuncAlways == SCE_GXM_STENCIL_FUNC_ALWAYS, "stencil always");
static_assert(1u << kStencilFuncShift == SCE_GXM_STENCIL_FUNC_LESS, "stencil less");
static_assert(2u << kStencilFuncShift == SCE_GXM_STENCIL_FUNC_EQUAL, "stencil equal");
static_assert(3u << kStencilFuncShift == SCE_GXM_STENCIL_FUNC_LESS_EQUAL, "stencil less or equal");
static_assert(4u << kStencilFuncShift == SCE_GXM_STENCIL_FUNC_GREATER, "stencil greater");
static_assert(5u << kStencilFuncShift == SCE_GXM_STENCIL_FUNC_NOT_EQUAL, "stencil not equal");
static_assert(6u << kStencilFuncShift == SCE_GXM_STENCIL_FUNC_GREATER_EQUAL, "stencil greater or equal");

// gpu::StencilOp is in libgxm's order, so state.cpp passes it through.
static_assert(int(gpu::STENCIL_KEEP) == SCE_GXM_STENCIL_OP_KEEP && kStencilKeep == SCE_GXM_STENCIL_OP_KEEP, "keep");
static_assert(int(gpu::STENCIL_ZERO) == SCE_GXM_STENCIL_OP_ZERO, "zero");
static_assert(int(gpu::STENCIL_REPLACE) == SCE_GXM_STENCIL_OP_REPLACE && kStencilReplace == SCE_GXM_STENCIL_OP_REPLACE,
              "replace");
static_assert(int(gpu::STENCIL_INCR_SAT) == SCE_GXM_STENCIL_OP_INCR, "increment, saturating");
static_assert(int(gpu::STENCIL_DECR_SAT) == SCE_GXM_STENCIL_OP_DECR, "decrement, saturating");
static_assert(int(gpu::STENCIL_INVERT) == SCE_GXM_STENCIL_OP_INVERT, "invert");
static_assert(int(gpu::STENCIL_INCR) == SCE_GXM_STENCIL_OP_INCR_WRAP, "increment, wrapping");
static_assert(int(gpu::STENCIL_DECR) == SCE_GXM_STENCIL_OP_DECR_WRAP, "decrement, wrapping");

static_assert(kDepthWriteDisabled == SCE_GXM_DEPTH_WRITE_DISABLED && kDepthWriteEnabled == SCE_GXM_DEPTH_WRITE_ENABLED,
              "depth write");
static_assert(kCullNone == SCE_GXM_CULL_NONE && kCullCw == SCE_GXM_CULL_CW && kCullCcw == SCE_GXM_CULL_CCW, "cull");
static_assert(kPolygonFill == SCE_GXM_POLYGON_MODE_TRIANGLE_FILL && kPolygonLine == SCE_GXM_POLYGON_MODE_LINE &&
                  kPolygonTriangleLine == SCE_GXM_POLYGON_MODE_TRIANGLE_LINE,
              "polygon mode");
static_assert(kPrimitiveTriangles == SCE_GXM_PRIMITIVE_TRIANGLES && kPrimitiveLines == SCE_GXM_PRIMITIVE_LINES &&
                  kPrimitiveTriangleStrip == SCE_GXM_PRIMITIVE_TRIANGLE_STRIP,
              "primitives");
static_assert(kIndexU16 == SCE_GXM_INDEX_FORMAT_U16 && kIndexU32 == SCE_GXM_INDEX_FORMAT_U32, "index formats");
static_assert(kRegionClipNone == SCE_GXM_REGION_CLIP_NONE && kRegionClipOutside == SCE_GXM_REGION_CLIP_OUTSIDE,
              "region clip");
static_assert(kTwoSidedDisabled == SCE_GXM_TWO_SIDED_DISABLED, "two sided");
static_assert(kFragmentProgramEnabled == SCE_GXM_FRAGMENT_PROGRAM_ENABLED, "fragment program mode");
static_assert(kFragmentProgramDisabled == SCE_GXM_FRAGMENT_PROGRAM_DISABLED, "fragment program mode");
static_assert(kWClampEnabled == SCE_GXM_WCLAMP_MODE_ENABLED, "w clamp");
static_assert(kFilterPoint == SCE_GXM_TEXTURE_FILTER_POINT && kFilterLinear == SCE_GXM_TEXTURE_FILTER_LINEAR,
              "filters");
static_assert(kMipFilterDisabled == SCE_GXM_TEXTURE_MIP_FILTER_DISABLED &&
                  kMipFilterEnabled == SCE_GXM_TEXTURE_MIP_FILTER_ENABLED,
              "mip filter");
static_assert(kAddressRepeat == SCE_GXM_TEXTURE_ADDR_REPEAT && kAddressMirror == SCE_GXM_TEXTURE_ADDR_MIRROR &&
                  kAddressClamp == SCE_GXM_TEXTURE_ADDR_CLAMP,
              "address modes");

}  // namespace
}  // namespace jet2::gxm
