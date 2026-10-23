// The render area's decompiled functions, each overriding its original (spec M14-D11): one
// JSRF_ROW(convention, address, function, original's first bytes, footprint, lockstep-only reason) per
// function. The hybrid host's table expands it into replacements (game/hybrid/src/rows/render.cpp), the
// native host into adapters over the translation (host_native/runtime/game_overrides.cpp).
// Spec M22-R2: every row of this list is OFF by default (JSRF_ROW_OFF expands to nothing in both hosts). Each costs the
// game thread more than the translation it overrides (device ABA, 2026-10-23: the render and draw rows off recovered
// 2.4 ms of the heavy window's game thread, 43.24 to 40.85 ms a frame, with the same draws). Change a row back to
// JSRF_ROW to select it; its tests stay.
// Spec M20 (plan batch B2, the renderer library's window 0x00154000-0x0015A000): a row whose calls reach the XDK's
// Direct3D functions or the render device's virtual methods has an effect outside guest memory that A/B would make
// twice, so it is lockstep-only and checked by the hash compare.
JSRF_ROW_OFF(FASTCALL, 0x00154250, render::transpose_matrix,
         "8B41048B51",
         footprints::object_at_ecx<sizeof(render::Matrix4)>, nullptr)
JSRF_ROW_OFF(THISCALL, 0x00154360, render::copy_transposed_transform,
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
