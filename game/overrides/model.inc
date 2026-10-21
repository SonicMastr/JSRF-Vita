// The model area's decompiled functions, each overriding its original (spec M14-D11): one
// JSRF_ROW(convention, address, function, original's first bytes, footprint, lockstep-only reason) per
// function. The hybrid host's table expands it into replacements (game/hybrid/src/rows/model.cpp), the
// native host into adapters over the translation (host_native/runtime/game_overrides.cpp).
// Key-frame tracks (tracks.cpp, spec M20): copies a 0x40-byte pose and replaces its first 0x20 bytes with the tracks
// sampled at a time. The matrix functions it calls write only that pose.
JSRF_ROW(CDECL, 0x0005DC90, model::sample_tracks, "8B44240883EC0C538B18",
         (footprints::object_at_argument<3, sizeof(model::Pose)>), nullptr)
