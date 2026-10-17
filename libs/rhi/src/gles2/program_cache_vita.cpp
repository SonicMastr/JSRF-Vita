// M15-D6: startup-only program cache. The verified archive's import/export calls ignore their length/format
// arguments; framing and GXP metadata checks must precede import (Vita notes section 2).
#include <vitaGL.h>
#include <psp2/io/stat.h>
#include <cstdio>
#include <cstring>
#include "gles2/program_cache.h"
#include "gles2/program_cache_vita.h"
#include "gles2/vita_compiler.h"
#include "gles2/host0_cache_seed.h"

#ifndef JSRF_VITA_SHADER_SEED_DIR
#define JSRF_VITA_SHADER_SEED_DIR ""
#endif
// The cache's directory and namespace tag (libs/rhi/CMakeLists.txt; M16 shader-cache namespace). The directory is a
// child of ux0:data/jsrf, which the writers below create first. Builds with different driver strings must not share a
// directory: the warm-up plan files are named by slot, not by driver.
#ifndef JSRF_VITA_SHADER_CACHE_DIR
#define JSRF_VITA_SHADER_CACHE_DIR "ux0:data/jsrf/shaders"
#endif
#ifndef JSRF_VITA_SHADER_CACHE_TAG
#define JSRF_VITA_SHADER_CACHE_TAG ""
#endif

namespace rhi::gles2 {
namespace {
constexpr char kDirectory[] = JSRF_VITA_SHADER_CACHE_DIR;
const std::string kDriver =
    vita_program_cache_driver(JSRF_VITAGL_SHA256, vita_shader_compiler_identity(), JSRF_VITA_SHADER_CACHE_TAG);
void cache_log(const ProgramCacheLog& log, const std::string& text) {
    if (log) log("shader cache: " + text);
    else std::fprintf(stderr, "shader cache: %s\n", text.c_str());
}
std::string cache_path(const std::string& identity) {
    return std::string(kDirectory) + "/" + program_cache_key(kDriver, identity) + ".bin";
}
bool read_cache(const std::string& path, std::vector<uint8_t>& bytes, size_t maximum = kMaxProgramCacheBytes) {
    FILE* file = std::fopen(path.c_str(), "rb");
    if (!file) return false;
    bool ok = std::fseek(file, 0, SEEK_END) == 0;
    const long length = ok ? std::ftell(file) : -1;
    ok = length > 0 && size_t(length) <= maximum && std::fseek(file, 0, SEEK_SET) == 0;
    if (ok) {
        bytes.resize(size_t(length));
        ok = std::fread(bytes.data(), 1, bytes.size(), file) == bytes.size() && std::fgetc(file) == EOF &&
             !std::ferror(file);
    }
    if (std::fclose(file) != 0) ok = false;
    return ok;
}
bool valid_shader(const std::vector<uint8_t>& binary, const BinaryShader& shader, SceGxmProgramType type) {
    if (!valid_vita_program_metadata(binary, shader)) return false;
    // Serialized stages need not be aligned. SDK program access uses an aligned copy, as vitaGL's importer does.
    std::vector<uint32_t> aligned((shader.program_bytes + 3) / 4);
    std::memcpy(aligned.data(), binary.data() + shader.program_offset, shader.program_bytes);
    const auto* program = reinterpret_cast<const SceGxmProgram*>(aligned.data());
    return sceGxmProgramCheck(program) == 0 && sceGxmProgramGetSize(program) <= shader.program_bytes &&
           sceGxmProgramGetType(program) == type;
}
bool valid_binary(const std::vector<uint8_t>& binary) {
    VitaProgramBinary stages;
    return split_vita_program_binary(binary, stages) && valid_shader(binary, stages.vertex, SCE_GXM_VERTEX_PROGRAM) &&
           valid_shader(binary, stages.fragment, SCE_GXM_FRAGMENT_PROGRAM);
}
std::string plan_path(size_t slot, bool attempted) {
    return std::string(kDirectory) + "/warmup-" + std::to_string(slot) + (attempted ? ".attempted" : ".pending");
}
bool exists(const std::string& path) {
    SceIoStat status{};
    return sceIoGetstat(path.c_str(), &status) == 0;
}
}  // namespace

void load_vita_shader_index(ShaderPlanIndex& index) {
    if (!JSRF_VITAGL_CACHE_VERIFIED) return;
    index = ShaderPlanIndex{};
    // Scan before guest/watchdog startup. Rereading every older record for
    // each new pair exceeded ten seconds in one actual frame (M16-D2a).
    // Retain short fingerprints, not source strings.
    for (size_t slot = 0; slot < kMaxDeferredShaderPlans; ++slot) for (bool attempted : {false, true}) {
        const auto path = plan_path(slot, attempted);
        if (!exists(path)) continue;
        std::vector<uint8_t> bytes;
        ShaderPlan plan;
        std::string key;
        if (read_cache(path, bytes, kMaxProgramIdentityBytes + 2048) && decode_shader_plan(bytes, kDriver, plan)) {
            const auto identity = shader_plan_identity(plan);
            key = program_cache_key(kDriver, identity);
            if (attempted) {
                std::vector<uint8_t> cached, binary;
                // Retire only completed requests whose exact driver/source/
                // bindings/profile cache validates through both framing and
                // SDK GXP checks. Failed/corrupt/unexported attempts stay put.
                // This runs only before guest startup (M16-D2a).
                if (read_cache(cache_path(identity), cached) &&
                    decode_program_cache(cached, kDriver, identity, binary) && valid_binary(binary) &&
                    std::remove(path.c_str()) == 0) continue;
            }
        }
        index.observe(slot, attempted, key); // Malformed files remain occupied.
    }
}

bool queue_vita_shader_plan(const ShaderPlan& plan, ShaderPlanIndex& index, const ProgramCacheLog& log) {
    if (!JSRF_VITAGL_CACHE_VERIFIED) return false;
    const auto identity = shader_plan_identity(plan);
    const auto record = encode_shader_plan(kDriver, plan);
    if (identity.empty() || record.empty()) return false;
    const auto key = program_cache_key(kDriver, identity);
    const auto status = index.status(key, [&](size_t slot, bool attempted) {
        std::vector<uint8_t> bytes;
        ShaderPlan stored;
        // Fingerprints select candidates only. Full framing and identity
        // prevent collisions from suppressing or aliasing a different plan.
        return read_cache(plan_path(slot, attempted), bytes, kMaxProgramIdentityBytes + 2048) &&
            decode_shader_plan(bytes, kDriver, stored) && shader_plan_identity(stored) == identity;
    });
    if (status != ShaderPlanStatus::Missing) return status == ShaderPlanStatus::Pending;
    const size_t empty = index.first_empty();
    if (empty == kMaxDeferredShaderPlans) { cache_log(log, "startup plan budget reached"); return false; }
    sceIoMkdir("ux0:data/jsrf", 0777);
    sceIoMkdir(kDirectory, 0777);
    const auto path = plan_path(empty, false), temporary = path + ".tmp";
    FILE* file = std::fopen(temporary.c_str(), "wb");
    if (!file) return false;
    bool ok = std::fwrite(record.data(), 1, record.size(), file) == record.size();
    if (std::fclose(file) != 0) ok = false;
    if (ok) ok = std::rename(temporary.c_str(), path.c_str()) == 0;
    if (!ok) std::remove(temporary.c_str());
    if (ok) index.observe(empty, false, key);
    cache_log(log, std::string(ok ? "queued startup plan " : "startup plan write failed ") + path);
    return ok;
}

bool next_vita_shader_plan(ShaderPlan& out, ShaderPlanIndex& index, const ProgramCacheLog& log) {
    if (!JSRF_VITAGL_CACHE_VERIFIED) return false;
    for (size_t slot = 0; slot < kMaxDeferredShaderPlans; ++slot) {
        const auto path = plan_path(slot, false), attempted = plan_path(slot, true);
        if (!exists(path)) continue;
        std::vector<uint8_t> record;
        ShaderPlan plan;
        const bool valid = read_cache(path, record, kMaxProgramIdentityBytes + 2048) &&
                           decode_shader_plan(record, kDriver, plan);
        // Claim before entering the compiler. A compiler crash must not
        // make every later startup repeat that crash (M16-D3).
        if (exists(attempted) || std::rename(path.c_str(), attempted.c_str()) != 0) {
            cache_log(log, "cannot claim startup plan " + path); continue;
        }
        index.claim(slot);
        cache_log(log, std::string(valid ? "claimed startup plan " : "rejected startup plan ") + path);
        if (valid) { out = std::move(plan); return true; }
    }
    return false;
}

uint32_t load_vita_program(const std::string& identity, const ProgramCacheLog& log) {
    // Serialization has build-time variants upstream. Enable this parser only for the archive actually inspected.
    if (!JSRF_VITAGL_CACHE_VERIFIED) {
        cache_log(log, "unverified driver serialization; compiling source");
        return 0;
    }
    const std::string primary_path = cache_path(identity);
    std::string path;
    std::vector<uint8_t> record, binary;
    if (!read_cache_with_host0_seed(primary_path, program_cache_key(kDriver, identity),
                                   JSRF_VITA_SHADER_SEED_DIR, read_cache, record, path)) {
        cache_log(log, "miss " + path + "; compiling source");
        return 0;
    }
    if (!decode_program_cache(record, kDriver, identity, binary) || !valid_binary(binary)) {
        cache_log(log, "rejected " + path + "; compiling source");
        return 0;
    }
    const GLuint program = glCreateProgram();
    if (!program) return 0;
    glProgramBinary(program, 0, binary.data(), GLsizei(binary.size()));
    GLint linked = 0;
    glGetProgramiv(program, GL_LINK_STATUS, &linked);
    const GLenum error = glGetError();
    if (!linked || error != GL_NO_ERROR) {
        glDeleteProgram(program);
        cache_log(log, "import failed " + path + " (GL error " + std::to_string(error) + "); compiling source");
        return 0;
    }
    cache_log(log, "hit " + path);
    return program;
}

void save_vita_program(uint32_t program, const std::string& identity, const ProgramCacheLog& log) {
    if (!JSRF_VITAGL_CACHE_VERIFIED) return;
    GLint length = 0;
    glGetProgramiv(program, GL_PROGRAM_BINARY_LENGTH, &length);
    if (length <= 0 || size_t(length) > kMaxProgramBinaryBytes) return;
    std::vector<uint8_t> binary(static_cast<size_t>(length));
    GLsizei written = 0;
    GLenum format = 0;  // Installed exporter leaves this untouched and importer ignores it (notes section 2).
    glGetProgramBinary(program, length, &written, &format, binary.data());
    if (glGetError() != GL_NO_ERROR || written != length || !valid_binary(binary)) {
        cache_log(log, "export rejected; compiled program remains active");
        return;
    }
    const auto record = encode_program_cache(kDriver, identity, binary);
    if (record.empty()) return;
    sceIoMkdir("ux0:data/jsrf", 0777);
    sceIoMkdir(kDirectory, 0777);
    const std::string path = cache_path(identity), temporary = path + ".tmp";
    FILE* file = std::fopen(temporary.c_str(), "wb");
    if (!file) {
        cache_log(log, "cannot write " + temporary);
        return;
    }
    bool ok = std::fwrite(record.data(), 1, record.size(), file) == record.size();
    if (std::fclose(file) != 0) ok = false;
    if (ok && std::rename(temporary.c_str(), path.c_str()) != 0) {
        // Some device filesystems refuse replacement. Only this owned cache entry is removed, after closing the temp.
        ok = std::remove(path.c_str()) == 0 && std::rename(temporary.c_str(), path.c_str()) == 0;
    }
    if (!ok) std::remove(temporary.c_str());
    cache_log(log, std::string(ok ? "stored " : "write failed ") + path);
}
}  // namespace rhi::gles2
