/* The game's names for parts of Direct3D's globals block (d3d_globals.h). Offsets are the XBE addresses of
   XDK/D3D/globals.cpp's definitions minus the block's base, 0x0019DCE0. */
D3D__IndexData = jet2_d3d_globals + 0x1F4;      /* 0x0019DED4 */
D3D__DirtyFlags = jet2_d3d_globals + 0x1F8;     /* 0x0019DED8 */
D3D__TextureState = jet2_d3d_globals + 0x200;   /* 0x0019DEE0: DWORD[4][32] */
D3D__RenderState = jet2_d3d_globals + 0x400;    /* 0x0019E0E0: DWORD[], on through the deferred states at 0x0019E228 */
