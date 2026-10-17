#pragma once
// The key collector of the GXM device fixtures (spec M17-D15.3, D10; plan Task 31): the PC half of the fixtures' bank.
//
// apps/gxm_smoke runs fixture_suite.cpp's frames through the product's renderer, strictly: a draw whose program is not in
// ux0:data/jsrf/gxm-smoke-bank.bin fails the run. This runs the very same suite (the same code, so the same frames) in
// SmokeRenderer's Collect mode on the bank collector of --gxm-identities (host_common/gxm_identities.h), which derives the
// keys with rhi::gxm::m17::KeyDeriver exactly as the renderer does (apply_uploads, each draw, apply_destroys), and writes
// one .gxmkey identity file per distinct key. tools/gxmbank/gxmbank.py turns the folder into the bank.
//
// The fixtures run the renderer without --gxm-gles2-compat, so only the normal keys are written (CompatStates::NormalOnly).
// The files hold no game data (the frames are synthetic), but they use the identity format and the same repository rule
// as the game's: the folder must exist and lie outside the repository.
#include <cstdint>
#include <filesystem>
#include <string>

#include "gxm_identities.h"

namespace gxm_smoke {

// Runs the fixture suite on the collector. `counts` is what the collector saw, also when the run failed part way (a frame
// refused by validation, a file that could not be written); `err` names the failure.
bool collect_fixture_keys(const std::filesystem::path& folder, uint32_t fast_vertex_lowering,
                          host::GxmIdentityCounts& counts, std::string& err);

}  // namespace gxm_smoke
