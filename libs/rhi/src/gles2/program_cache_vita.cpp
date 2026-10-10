// M15-D6: startup-only program cache. The verified archive's import/export calls ignore their length/format
// arguments; framing and GXP metadata checks must precede import (Vita notes section 2).
#include <vitaGL.h>
#include <psp2/io/stat.h>
#include <cstdio>
#include <cstring>
#include "gles2/program_cache.h"
#include "gles2/program_cache_vita.h"

namespace rhi::gles2 {
namespace {
constexpr char kDirectory[] = "ux0:data/jsrf/shaders";
const std::string kDriver = "vitaGL program format v1 " JSRF_VITAGL_SHA256;
std::string cache_path(const std::string& identity) {
    return std::string(kDirectory) + "/" + program_cache_key(kDriver, identity) + ".bin";
}
bool read_cache(const std::string& path, std::vector<uint8_t>& bytes) {
    FILE* file = std::fopen(path.c_str(), "rb");
    if (!file) return false;
    bool ok = std::fseek(file, 0, SEEK_END) == 0;
    const long length = ok ? std::ftell(file) : -1;
    ok = length > 0 && size_t(length) <= kMaxProgramCacheBytes && std::fseek(file, 0, SEEK_SET) == 0;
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
}  // namespace

uint32_t load_vita_program(const std::string& identity) {
    // Serialization has build-time variants upstream. Enable this parser only for the archive actually inspected.
    if (!JSRF_VITAGL_CACHE_VERIFIED) return 0;
    const std::string path = cache_path(identity);
    std::vector<uint8_t> record, binary;
    if (!read_cache(path, record)) {
        std::fprintf(stderr, "shader cache: miss %s; compiling source\n", path.c_str());
        return 0;
    }
    if (!decode_program_cache(record, kDriver, identity, binary) || !valid_binary(binary)) {
        std::fprintf(stderr, "shader cache: rejected %s; compiling source\n", path.c_str());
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
        std::fprintf(stderr, "shader cache: import failed %s (GL 0x%x); compiling source\n", path.c_str(), error);
        return 0;
    }
    std::fprintf(stderr, "shader cache: hit %s\n", path.c_str());
    return program;
}

void save_vita_program(uint32_t program, const std::string& identity) {
    if (!JSRF_VITAGL_CACHE_VERIFIED) return;
    GLint length = 0;
    glGetProgramiv(program, GL_PROGRAM_BINARY_LENGTH, &length);
    if (length <= 0 || size_t(length) > kMaxProgramBinaryBytes) return;
    std::vector<uint8_t> binary(static_cast<size_t>(length));
    GLsizei written = 0;
    GLenum format = 0;  // Installed exporter leaves this untouched and importer ignores it (notes section 2).
    glGetProgramBinary(program, length, &written, &format, binary.data());
    if (glGetError() != GL_NO_ERROR || written != length || !valid_binary(binary)) {
        std::fprintf(stderr, "shader cache: export rejected; compiled program remains active\n");
        return;
    }
    const auto record = encode_program_cache(kDriver, identity, binary);
    if (record.empty()) return;
    sceIoMkdir("ux0:data/jsrf", 0777);
    sceIoMkdir(kDirectory, 0777);
    const std::string path = cache_path(identity), temporary = path + ".tmp";
    FILE* file = std::fopen(temporary.c_str(), "wb");
    if (!file) {
        std::fprintf(stderr, "shader cache: cannot write %s\n", temporary.c_str());
        return;
    }
    bool ok = std::fwrite(record.data(), 1, record.size(), file) == record.size();
    if (std::fclose(file) != 0) ok = false;
    if (ok && std::rename(temporary.c_str(), path.c_str()) != 0) {
        // Some device filesystems refuse replacement. Only this owned cache entry is removed, after closing the temp.
        ok = std::remove(path.c_str()) == 0 && std::rename(temporary.c_str(), path.c_str()) == 0;
    }
    if (!ok) std::remove(temporary.c_str());
    std::fprintf(stderr, "shader cache: %s %s\n", ok ? "stored" : "write failed", path.c_str());
}
}  // namespace rhi::gles2
