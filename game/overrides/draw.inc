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
// The renderer's gamma ramp (gamma.cpp; plan M18 T6.4): it returns an HRESULT in EAX.
JSRF_ROW(STDCALL, 0x00151DD0, draw::build_gamma_ramp, "558BEC83E4F8", footprints::gamma_tables_written, nullptr)
