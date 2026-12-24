// From here on the names of the game's two state arrays mean the classes that mark what is written (state_marks.h,
// which must be included first). After the arrays' declarations: in the build's copy of d3d8.h (build/patch_xdk.py) for
// the game's code, and in the parts of host/device.cpp that write the game's arrays (calls_patches.py).
// No include guard: device.cpp switches the names three times.
#define D3D__RenderState (::jet2::calls::marked_render_states(::D3D__RenderState))
#define D3D__TextureState (::jet2::calls::marked_texture_states(::D3D__TextureState))
