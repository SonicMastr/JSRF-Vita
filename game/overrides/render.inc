// The render area's decompiled functions, each overriding its original (spec M14-D11): one
// JSRF_ROW(convention, address, function, original's first bytes, footprint, lockstep-only reason) per
// function. The hybrid host's table expands it into replacements (game/hybrid/src/rows/render.cpp), the
// native host into adapters over the translation (host_native/runtime/game_overrides.cpp).
// Spec M22-R2 switched every row of this list off: one at a time, each costs the game thread more than the translation
// it overrides (device ABA, 2026-10-23: 2.4 ms a frame). Spec M22-R7 measured the whole chain as bodies written in the
// original's order of loads: the same cost as the translations plus the bridges, so they stay off. Spec M22-R8 turns on
// only the rows rewritten as programs of their own (same bytes, fewer loads): 0x0014DB70 with its callee 0x00154360.
// 0x001542A0 (get_transform) is not a function in symbols/functions.csv (Ghidra has it inside no function and
// discovered_functions.csv omits it), so it cannot be a row; set_vertex_constants calls it as C++ when the context's
// slot +0x68 holds that address.
// Spec M20 (plan batch B2, the renderer library's window 0x00154000-0x0015A000): a row whose calls reach the XDK's
// Direct3D functions or the render device's virtual methods has an effect outside guest memory that A/B would make
// twice, so it is lockstep-only and checked by the hash compare.
JSRF_ROW_OFF(FASTCALL, 0x00154250, render::transpose_matrix,
         "8B41048B51",
         footprints::object_at_ecx<sizeof(render::Matrix4)>, nullptr)
JSRF_ROW(THISCALL, 0x00154360, render::copy_transposed_transform,
         "8BC18B4864",
         (footprints::object_at_argument<0, sizeof(render::Matrix4)>), nullptr)
JSRF_ROW_OFF(STDCALL, 0x00154420, render::set_transform,
         "558BEC8B45",
         footprints::nothing, kXdkCalls)
// A tail jump to the object's own slot 0x6C: no RET of its own, the slot pops the three dwords.
JSRF_ROW_OFF(STDCALL, 0x00154520, render::forward_state_plus_6,
         "8B4424048B088B54240883C206",
         footprints::nothing, kRendererCalls)
JSRF_ROW_OFF(STDCALL, 0x00154540, render::forward_state_plus_2,
         "8B4424048B088B54240883C202",
         footprints::nothing, kRendererCalls)
JSRF_ROW_OFF(STDCALL, 0x00155B20, render::set_stream_source,
         "8B4424048B4810",
         footprints::nothing, kXdkCalls)
JSRF_ROW_OFF(STDCALL, 0x00155B40, render::set_vertex_shader,
         "A1184C2600",
         footprints::nothing, kXdkCalls)
// The primitive batch's draws add to the statistics block and call D3DDevice_DrawVertices or DrawIndexedVertices.
JSRF_ROW_OFF(STDCALL, 0x00155B80, render::draw_triangle_strip_all,
         "8B0DEC5026008B4424048B40148B510883",
         footprints::nothing, kXdkCalls)
JSRF_ROW_OFF(STDCALL, 0x00155BC0, render::draw_triangle_list_all,
         "8B4C2404B8",
         footprints::nothing, kXdkCalls)
JSRF_ROW_OFF(STDCALL, 0x00155C00, render::draw_triangle_strip_n,
         "A1EC5026008B50088B4C240803D1895008A1EC5026008B500C83",
         footprints::nothing, kXdkCalls)
JSRF_ROW_OFF(STDCALL, 0x00155C30, render::draw_triangle_list_n,
         "8B0DEC5026008B51088B442408",
         footprints::nothing, kXdkCalls)
JSRF_ROW_OFF(STDCALL, 0x00155C70, render::draw_quad_list_all,
         "8B0DEC5026008B4424048B50",
         footprints::nothing, kXdkCalls)
JSRF_ROW_OFF(STDCALL, 0x00155CB0, render::draw_quad_list_n,
         "A1EC5026008B50088B4C240803D1895008A1EC502600FF400C8D048D",
         footprints::nothing, kXdkCalls)
JSRF_ROW_OFF(STDCALL, 0x00155CE0, render::draw_line_strip_all,
         "8B0DEC5026008B4424048B40148B510848",
         footprints::nothing, kXdkCalls)
JSRF_ROW_OFF(STDCALL, 0x00155D20, render::draw_line_list_all,
         "8B0DEC5026008B51088B4424048B4014D1",
         footprints::nothing, kXdkCalls)
JSRF_ROW_OFF(STDCALL, 0x00155D60, render::draw_point_list_all,
         "8B0DEC5026008B51088B4424048B401403",
         footprints::nothing, kXdkCalls)
JSRF_ROW_OFF(STDCALL, 0x00155DA0, render::draw_line_strip_n,
         "A1EC5026008B50088B4C240803D1895008A1EC5026008B500C42",
         footprints::nothing, kXdkCalls)
JSRF_ROW_OFF(STDCALL, 0x00155DD0, render::draw_line_list_n,
         "A1EC5026008B50088B4C240803D1895008A1EC502600FF400C8D0409",
         footprints::nothing, kXdkCalls)
JSRF_ROW_OFF(STDCALL, 0x00155E00, render::draw_point_list_n,
         "A1EC5026008B50088B4C240803D1895008A1EC5026008B500C51",
         footprints::nothing, kXdkCalls)
JSRF_ROW_OFF(STDCALL, 0x00155E30, render::lock_vertex_buffer,
         "8B44240C8B4C2408",
         footprints::nothing, kXdkCalls)
JSRF_ROW_OFF(STDCALL, 0x00155EF0, render::draw_indexed_list_all,
         "8B0DEC5026008B51088B44240456",
         footprints::nothing, kXdkCalls)
JSRF_ROW_OFF(STDCALL, 0x00155F40, render::draw_indexed_list_n,
         "A1EC5026008B4808568B74240C03CE894808A1EC502600FF400C8B4424088B48086A0051E827",
         footprints::nothing, kXdkCalls)
JSRF_ROW_OFF(STDCALL, 0x00155F90, render::draw_indexed_strip_all,
         "8B0DEC5026008B4424048B51",
         footprints::nothing, kXdkCalls)
JSRF_ROW_OFF(STDCALL, 0x00155FE0, render::draw_indexed_strip_n,
         "A1EC5026008B4808568B74240C03CE894808A1EC502600FF400C8B4424088B48086A0051E887",
         footprints::nothing, kXdkCalls)
// It writes one dword through its second stack argument.
JSRF_ROW_OFF(STDCALL, 0x00156030, render::read_index_buffer_word,
         "8B4424048B4808",
         (footprints::object_at_argument<1, 4>), nullptr)
JSRF_ROW_OFF(STDCALL, 0x00159700, render::set_stage_mode,
         "8B4C240C83",
         footprints::nothing, kRendererCalls)
JSRF_ROW_OFF(STDCALL, 0x00159860, render::clear_stage_mode,
         "8B4424088B0D",
         footprints::nothing, kRendererCalls)
JSRF_ROW_OFF(STDCALL, 0x00159890, render::set_stage_matrix,
         "558BEC568B",
         footprints::nothing, kRendererCalls)
// Spec M22-R7: the rest of the hottest render chain (the translations' ms a frame in the heavy window, p46cpu): the
// vertex constant dispatcher 0x0014DB70 (0.41, with 0x00154360 and 0x00154250 above, 0.47), the frustum sphere test
// 0x00153C50 (0.18) with 0x00153B70 (0.21, only called from it), the texture table setter, the keyframe cursor, the
// object update loops and three state wrappers. A row that reaches the XDK or a render object's method is
// lockstep-only; the pure ones are checked by A/B.
JSRF_ROW(STDCALL, 0x0014DB70, render::set_vertex_constants,
         "558BEC8B451085C05356570F",
         footprints::nothing, kXdkCalls)
JSRF_ROW_OFF(STDCALL, 0x00153C50, render::sphere_in_view,
         "8B4C2408F30F104108F30F10",
         footprints::nothing, nullptr)
JSRF_ROW_OFF(STDCALL, 0x0014FDE0, render::set_texture_by_index,
         "8B44240C3B05704F26007D30",
         footprints::nothing, kXdkCalls)
JSRF_ROW_OFF(STDCALL, 0x00150170, render::set_stage_addressing,
         "8B44240CF6C40775050D0007",
         footprints::nothing, nullptr)
JSRF_ROW_OFF(STDCALL, 0x001542A0, render::get_transform,
         "8B44240883F801568B742410",
         footprints::nothing, kXdkCalls)
JSRF_ROW_OFF(STDCALL, 0x0014D9F0, render::set_shader_record,
         "8B4424048B480C8B15D85026",
         footprints::nothing, kXdkCalls)
JSRF_ROW_OFF(STDCALL, 0x0014DA20, render::clear_shader_block,
         "C705184C260000000000C204",
         footprints::nothing, nullptr)
JSRF_ROW_OFF(FASTCALL, 0x0015F3D0, render::select_keyframe,
         "8B41043BC27E15538B410C8B",
         (footprints::bytes_at_ecx<0x10, 8>), nullptr)
JSRF_ROW_OFF(FASTCALL, 0x0015F3F0, render::blend_keyframes,
         "8B44240483F80074373D0000",
         (footprints::bytes_at_edx<0, 16>), nullptr)
JSRF_ROW_OFF(STDCALL, 0x0015F4A0, render::select_keyframe_of,
         "8B4424048B5424088B4844E8",
         footprints::keyframe_cursor_of_owner, nullptr)
JSRF_ROW_OFF(STDCALL, 0x0015F4C0, render::blend_keyframes_of,
         "8B44240C8B4C24048B542408",
         (footprints::bytes_at_argument<1, 0, 16>), nullptr)
JSRF_ROW_OFF(STDCALL, 0x0016B720, render::run_pending_calls,
         "568B7424088B460C85C07468",
         footprints::nothing, kRendererCalls)
// OFF: the members' slot 0x20 reaches the kernel (the virtual clock moves), and the stack scrub of a pristine run
// (spec M11-D8) stops on an original that lets other code run. The function and its test stay.
JSRF_ROW_OFF(STDCALL, 0x00169F50, render::call_each_member,
         "578B7C24088B470C85C0742F",
         footprints::nothing, kRendererCalls)
