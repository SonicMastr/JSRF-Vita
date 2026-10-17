#pragma once
// The shader-identity log (--shader-identities, README "Preparing the Vita's shader cache offline"): every program pair
// the GLES2 backend builds, written once as the exact identity its program cache keys (shader_plan_identity: sources,
// ordered bindings, strictness). tools/shaderseed/ prepares the Vita's cache records from these files on the PC, so the
// device never compiles a shader during play. The identities hold generated source for the game's own shaders: write
// them only outside the repository (AGENTS rule 3).
#include <string>

namespace rhi::gles2 {
// "<16 hex digits>.identity": program_cache_key("JSRF shader identity v1", identity), which names the identity alone,
// so one folder collects the pairs of every driver and build.
std::string shader_identity_file_name(const std::string& identity);
// Writes `identity` to `folder`/shader_identity_file_name(identity) unless that file exists. The bytes go to a temporary
// name first and are renamed into place, so a reader never sees a partial file. False with `err` set on failure.
bool record_shader_identity(const std::string& folder, const std::string& identity, std::string& err);
}  // namespace rhi::gles2
