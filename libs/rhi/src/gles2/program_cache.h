#pragma once
// M15-D6: bounded cache records and installed vitaGL's serialized program framing; no GL/device calls here.
#include <cstdint>
#include <string>
#include <vector>

namespace rhi::gles2 {
constexpr size_t kMaxProgramBinaryBytes = 4u << 20;
constexpr size_t kMaxProgramIdentityBytes = 256u << 10;
constexpr size_t kMaxProgramCacheBytes = kMaxProgramBinaryBytes + kMaxProgramIdentityBytes + 1024 + 32;
std::string program_cache_key(const std::string& driver, const std::string& identity);
// The Vita program cache's namespace (M16 shader-cache namespace). A record holds the driver string it was made under,
// and decode_program_cache refuses any other, so every input that can change a compiled binary is in it:
//   - the compiler settings, as "shark O<optimization> fastmath=<0|1> fastprecision=<0|1> fastint=<0|1>"
//     (vitaGL.h vglSetupRuntimeShaderCompiler's arguments; vita_compiler.h holds the values);
//   - the driver string "vitaGL program format v1 <archive SHA-256> <compiler identity>", plus " <tag>" when the build
//     sets a cache tag (JSRF_VITA_SHADER_CACHE_TAG). With no tag the string is exactly what every earlier build used,
//     so existing caches keep hitting; a tag keeps the records of an experiment (another compiler, an offline seed)
//     apart from the default ones.
std::string vita_compiler_identity(int optimization, bool fast_math, bool fast_precision, bool fast_int);
std::string vita_program_cache_driver(const std::string& archive_sha256, const std::string& compiler_identity,
                                      const std::string& tag);
std::vector<uint8_t> encode_program_cache(const std::string& driver, const std::string& identity,
                                        const std::vector<uint8_t>& binary);
// On failure the output is untouched. Exact source/driver matching protects against hash collisions and stale binaries.
bool decode_program_cache(const std::vector<uint8_t>& data, const std::string& driver,
                          const std::string& identity, std::vector<uint8_t>& binary);
struct BinaryShader {
    size_t indices_offset = 0, matrix_count = 0, program_offset = 0, program_bytes = 0;
};
struct VitaProgramBinary { BinaryShader vertex, fragment; };
// Installed libvitaGL.a custom_shaders.o copies 16 eight-byte attributes after the highest index, then two
// length-prefixed shaders. Each shader starts with a matrix count and those parameter indices (Vita notes §2).
// GPU program contents are checked through the device SDK after this framing check.
bool split_vita_program_binary(const std::vector<uint8_t>& binary, VitaProgramBinary& out);
// Bounds the GXP header, parameter records/names and matrix indices. This does not validate GPU instructions;
// the device additionally calls sceGxmProgramCheck. GXP layout source: Vita notes section 2.
bool valid_vita_program_metadata(const std::vector<uint8_t>& binary, const BinaryShader& shader);
}  // namespace rhi::gles2
