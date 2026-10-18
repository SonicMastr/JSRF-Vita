#include <doctest/doctest.h>
#include "gxm_build_identity.h"
#include <cstring>
#include <string>

// The generated stamp (libs/rhi/cmake/gxm_build_identity.cmake, spec M17-D10): the configure-time cases live in
// tests/cmake/gxm_build_identity; this checks the header the build actually generated.
using namespace rhi::gxm::m17::identity;

TEST_CASE("GXM M17 build identity: the generated stamp is well formed") {
    CHECK(std::strlen(kEmitterDigest) == 64);
    for (const char c : std::string(kEmitterDigest)) CHECK(((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f')));
    // 2: the fixed-function vertex key gained its stage_fragment byte; 3: its gles2_arithmetic byte (M17-D1); 4: the
    // NV2A vertex key's gles2_arithmetic byte.
    CHECK(kBankFormat == 4);
    CHECK(kCgOptionsMask == 0);
}
TEST_CASE("GXM M17 build identity: the fast-vertex-lowering value is the build's setting") {
    // JSRF_FAST_VERTEX_LOWERING is the renderer-neutral name (plan Task 3); the GLES2 name is its older alias.
#if defined(JSRF_FAST_VERTEX_LOWERING)
    CHECK(kFastVertexLowering == (JSRF_FAST_VERTEX_LOWERING ? 1u : 0u));
#elif defined(JSRF_GLES2_FAST_VERTEX_LOWERING)
    CHECK(kFastVertexLowering == (JSRF_GLES2_FAST_VERTEX_LOWERING ? 1u : 0u));
#endif
    CHECK(kFastVertexLowering <= 1);
}
