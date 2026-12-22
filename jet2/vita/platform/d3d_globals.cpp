// The storage for d3d_globals.h. The table contents are the XDK's defaults, checked equal to the retail image at the
// same addresses; the globals block is zero there.
#include "d3d_globals.h"

extern "C" {

alignas(32) unsigned char jet2_d3d_globals[kJet2D3dGlobalsBytes];

// The game's names for parts of the block: offsets are the XBE addresses of XDK/D3D/globals.cpp's definitions minus
// the block's base, 0x0019DCE0. The assembler makes each a symbol of the block's own section, which moves with the
// module when the Vita loads it; the same sum in a linker script gave an absolute address, where the game faulted.
__asm__(".global D3D__IndexData\n.set D3D__IndexData, jet2_d3d_globals + 0x1F4\n"          // 0x0019DED4
        ".global D3D__DirtyFlags\n.set D3D__DirtyFlags, jet2_d3d_globals + 0x1F8\n"        // 0x0019DED8
        ".global D3D__TextureState\n.set D3D__TextureState, jet2_d3d_globals + 0x200\n"    // 0x0019DEE0: DWORD[4][32]
        // 0x0019E0E0: DWORD[], on through the deferred states at 0x0019E228
        ".global D3D__RenderState\n.set D3D__RenderState, jet2_d3d_globals + 0x400\n");

extern const Jet2D3dTables jet2_d3d_tables = {
    // 0x0019A170: the 4x4 identity matrix
    {1.0f, 0.0f, 0.0f, 0.0f,
     0.0f, 1.0f, 0.0f, 0.0f,
     0.0f, 0.0f, 1.0f, 0.0f,
     0.0f, 0.0f, 0.0f, 1.0f},
    {},
    // 0x0019A5A0: initial texture-stage states, one byte per state (D3DTSS_COLOROP onwards)
    {0x01, 0x01, 0x01, 0x01, 0x01, 0x00, 0x00, 0x00,
     0x01, 0x00, 0x00, 0x00, 0x01, 0x01, 0x02, 0x01,
     0x01, 0x01, 0x02, 0x01, 0x01, 0x00, 0x00, 0x00,
     0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00},
    // 0x0019A5C0: initial render states 57..145; SWAPFILTER (116) and MULTISAMPLEMODE (135) are placeholders
    {0x00000203, 0x00000207, 0x00000000, 0x00000000, 0x00000000, 0x00000001, 0x00000000, 0x00000001,
     0x00000000, 0x00001d01, 0x01010101, 0x00001e00, 0x00001e00, 0x00000207, 0x00000000, 0xffffffff,
     0xffffffff, 0x00008006, 0x00000000, 0x00000004, 0x00000000, 0x00000000, 0x00000000, 0x00000000,
     0x00000000, 0x00000000, 0x00000000, 0x00000000, 0x3f800000, 0x3f800000, 0x00000000, 0x00000000,
     0x00000000, 0x00000000, 0x00000000, 0x00000001, 0x00000000, 0x00000001, 0x00000001, 0x00000002,
     0x00000001, 0x00000000, 0x00000000, 0x00000002, 0x00000001, 0x00000000, 0x00000000, 0x00000000,
     0x00000000, 0x3f800000, 0x00000000, 0x00000000, 0x00000000, 0x3f800000, 0x00000000, 0x00000000,
     0x42800000, 0x00000000, 0x3f800000, 0xdeadbeef, 0x00000000, 0x00000000, 0x00000000, 0x00001b02,
     0x00001b02, 0x00000000, 0x00000000, 0x00000002, 0x00000000, 0x00001e00, 0x00000900, 0x00000901,
     0xffffffff, 0x00000000, 0x00000000, 0x00000000, 0x00000001, 0xffffffff, 0xdeadbeef, 0x00000000,
     0x00000200, 0x3f800000, 0x00000001, 0x00000000, 0x00000001, 0x00000001, 0x00000000, 0x00000000,
     0x00000000},
};

}
