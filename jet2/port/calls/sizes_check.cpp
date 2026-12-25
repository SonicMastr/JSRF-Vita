// Checks calls/sizes.h and the word counts of state_words.h against Jet2's own structures. Built with the port (and by
// tests/calls/run.sh when the clone is there); nothing in it runs.
#include <stddef.h>

#include "recorded_state.h"
#include "sizes.h"
#include "state_words.h"
#include "xd3d.h"

namespace calls = jet2::calls;

static_assert(sizeof(XLight) == calls::kLightBytes, "XLight");
static_assert(sizeof(XMaterial) == calls::kMaterialBytes, "XMaterial");
static_assert(sizeof(XViewport) == calls::kViewportBytes, "XViewport");
static_assert(sizeof(XRect) == calls::kRectBytes, "XRect");
static_assert(sizeof(XMatrix) == calls::kMatrixBytes, "XMatrix");
static_assert(TS_MAX == calls::kTransforms, "TS_MAX");
static_assert(TS_PROJECTION == calls::kProjectionState, "TS_PROJECTION");
static_assert(TS_WORLD == calls::kWorldState, "TS_WORLD");
static_assert(sizeof(D3D__RenderState) == calls::kRenderStateWords * sizeof(uint32_t), "D3D__RenderState");
static_assert(sizeof(D3D__TextureState) == calls::kTextureStateWords * sizeof(uint32_t), "D3D__TextureState");
static_assert(offsetof(XResource, Common) == calls::kResourceCommonOffset, "XResource::Common");
static_assert(offsetof(XResource, Data) == calls::kResourceDataOffset, "XResource::Data");
static_assert(XCOMMON_REFCOUNT == calls::kCommonRefcountMask, "XCOMMON_REFCOUNT");
static_assert(XCOMMON_CREATED == calls::kCommonCreated, "XCOMMON_CREATED");
static_assert(sizeof(void*) != 4 || sizeof(XResource) == 12, "XResource is three words on the Vita");
