// The draw area's decompiled functions, each overriding its original (spec M14-D11): one
// JSRF_ROW(convention, address, function, original's first bytes, footprint, lockstep-only reason) per
// function. The hybrid host's table expands it into replacements (game/hybrid/src/rows/draw.cpp), the
// native host into adapters over the translation (host_native/runtime/game_overrides.cpp).
JSRF_ROW(FASTCALL, 0x00048100, draw::construct_draw_object,
         "8BC133C9BA0A",
         footprints::object_at_ecx<sizeof(draw::DrawObject)>, nullptr)
// It writes only the volume its first stack argument names (the matrix functions it calls write only that).
JSRF_ROW(CDECL, 0x0004A750, draw::transform_volume,
         "8B4424045355",
         (footprints::object_at_argument<0, sizeof(draw::Volume)>), nullptr)
// The renderer's gamma ramp and material colours (gamma.cpp, colour.cpp; plan M18 T6.3, T6.4). Each returns an HRESULT
// or a packed colour in EAX. The packers are thiscalls that never read ECX (bound as stdcall); they write nothing.
JSRF_ROW(STDCALL, 0x00151DD0, draw::build_gamma_ramp, "558BEC83E4F8", footprints::gamma_tables_written, nullptr)
JSRF_ROW(STDCALL, 0x001560C0, draw::pack_rgb, "5356578B7C24", footprints::nothing, nullptr)
JSRF_ROW(STDCALL, 0x00156050, draw::pack_argb, "5355568B7424", footprints::nothing, nullptr)
JSRF_ROW(STDCALL, 0x00150D90, draw::get_material_colour, "8B4424088B15", footprints::material_colour_written, nullptr)
// Spec M20: the renderer's record draw (draw_record.cpp), the hottest translated function of the title's game thread
// (3.9% of its translated samples, p31cpu). It writes nothing itself; the render objects it calls draw, so A/B would
// draw twice.
// OFF by default (spec M22-R2: the translation is faster; see render.inc).
JSRF_ROW_OFF(STDCALL, 0x00159650, draw::draw_record, "A1105126008B08", footprints::nothing,
         "calls the renderer's virtual methods, which draw: A/B would draw twice (spec M20-D3)")
