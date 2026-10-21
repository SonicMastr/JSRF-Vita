// The model area's decompiled functions, each overriding its original (spec M14-D11): one
// JSRF_ROW(convention, address, function, original's first bytes, footprint, lockstep-only reason) per
// function. The hybrid host's table expands it into replacements (game/hybrid/src/rows/model.cpp), the
// native host into adapters over the translation (host_native/runtime/game_overrides.cpp).
// Key-frame tracks (tracks.cpp, spec M20): copies a 0x40-byte pose and replaces its first 0x20 bytes with the tracks
// sampled at a time. The matrix functions it calls write only that pose.
JSRF_ROW(CDECL, 0x0005DC90, model::sample_tracks, "8B44240883EC0C538B18",
         (footprints::object_at_argument<3, sizeof(model::Pose)>), nullptr)
// Vectors (rotation.cpp). Both write only the result they return (their first argument); the math and matrix functions
// they call write nothing else.
JSRF_ROW(STDCALL, 0x00060220, model::axis_angle_quaternion, "83EC10D9442424",
         (footprints::object_at_argument<0, sizeof(matrix::Quaternion)>), nullptr)
JSRF_ROW(STDCALL, 0x0005FDB0, model::perpendicular_unit, "83EC0CD905D0431C00",
         (footprints::object_at_argument<0, sizeof(Vector3)>), nullptr)
// The emitter (emitter.h, blend.cpp). It writes only the live definition's blended fields, which lie between +0x294 and
// +0x45C of the emitter.
JSRF_ROW(FASTCALL, 0x00060E80, model::blend_definitions, "5355568BF1578DBEC00F",
         (footprints::bytes_at_ecx<0x294, 0x1C8>), nullptr)
// The emitter's timelines (timeline.cpp): a particle's scalar, left in ST0 as an unrounded double, and its packed colour.
// Neither writes anything but the sine and cosine's result dword, which is a game global.
JSRF_ROW(THISCALL, 0x000619D0, model::component_value, "D905D0431C00538B5C2408", footprints::nothing, nullptr)
JSRF_ROW(THISCALL, 0x000613F0, model::particle_colour, "83EC085355568BF18B86D414", footprints::nothing, nullptr)
