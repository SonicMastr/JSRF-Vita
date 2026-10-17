#include "gles2/program_cache.h"
#include <cstdio>
#include <cstring>

namespace rhi::gles2 {
namespace {
constexpr char kMagic[] = "JSRFPB01";
constexpr size_t kHeaderBytes = 32;
// FNV-1a 64, RFC 9923 (https://datatracker.ietf.org/doc/html/rfc9923): startup key/checksum, not authentication.
constexpr uint64_t kOffsetBasis = 14695981039346656037ull;
constexpr uint64_t kPrime = 1099511628211ull;
uint64_t hash_bytes(uint64_t value, const void* data, size_t bytes) {
    const auto* input = static_cast<const uint8_t*>(data);
    for (size_t i = 0; i < bytes; ++i) value = (value ^ input[i]) * kPrime;
    return value;
}
void append_integer(std::vector<uint8_t>& out, uint64_t value, unsigned bytes) {
    // Cache wire integers are little-endian on every host (M15 cache record v1).
    for (unsigned i = 0; i < bytes; ++i) out.push_back(uint8_t(value >> (i * 8)));
}
uint64_t read_integer(const std::vector<uint8_t>& data, size_t offset, unsigned bytes) {
    uint64_t value = 0;
    for (unsigned i = 0; i < bytes; ++i) value |= uint64_t(data[offset + i]) << (i * 8);
    return value;
}
bool valid_sizes(size_t driver, size_t identity, size_t binary) {
    return driver <= 1024 && identity <= kMaxProgramIdentityBytes && binary > 0 && binary <= kMaxProgramBinaryBytes;
}
bool shader(const std::vector<uint8_t>& data, size_t& cursor, BinaryShader& out) {
    if (data.size() - cursor < 4) return false;
    const size_t bytes = size_t(read_integer(data, cursor, 4));
    cursor += 4;
    if (bytes < 8 || bytes > data.size() - cursor) return false;
    const size_t matrices = size_t(read_integer(data, cursor, 4));
    // Bound before multiplying: the importer otherwise skips outside the payload (unserialize_shader +0x16..0x22).
    if (matrices > (bytes - 4) / 4) return false;
    const size_t metadata_bytes = (matrices + 1) * 4;
    if (bytes - metadata_bytes < 4) return false;
    out = {cursor + 4, matrices, cursor + metadata_bytes, bytes - metadata_bytes};
    cursor += bytes;
    return true;
}
}  // namespace

std::string program_cache_key(const std::string& driver, const std::string& identity) {
    uint64_t value = hash_bytes(kOffsetBasis, driver.data(), driver.size());
    const uint8_t separator = 0;
    value = hash_bytes(value, &separator, 1);
    value = hash_bytes(value, identity.data(), identity.size());
    char key[17]{};
    std::snprintf(key, sizeof key, "%016llx", static_cast<unsigned long long>(value));
    return key;
}

std::string vita_compiler_identity(int optimization, bool fast_math, bool fast_precision, bool fast_int) {
    return "shark O" + std::to_string(optimization) + " fastmath=" + std::to_string(int(fast_math)) +
           " fastprecision=" + std::to_string(int(fast_precision)) + " fastint=" + std::to_string(int(fast_int));
}

std::string vita_program_cache_driver(const std::string& archive_sha256, const std::string& compiler_identity,
                                      const std::string& tag) {
    std::string driver = "vitaGL program format v1 " + archive_sha256 + " " + compiler_identity;
    if (!tag.empty()) driver += " " + tag;
    return driver;
}

std::vector<uint8_t> encode_program_cache(const std::string& driver, const std::string& identity,
                                        const std::vector<uint8_t>& binary) {
    if (!valid_sizes(driver.size(), identity.size(), binary.size())) return {};
    std::vector<uint8_t> out(kMagic, kMagic + 8);
    append_integer(out, driver.size(), 4);
    append_integer(out, identity.size(), 4);
    append_integer(out, binary.size(), 4);
    append_integer(out, 0, 4);   // reserved flags; decoder refuses unknown formats
    append_integer(out, hash_bytes(kOffsetBasis, binary.data(), binary.size()), 8);
    out.insert(out.end(), driver.begin(), driver.end());
    out.insert(out.end(), identity.begin(), identity.end());
    out.insert(out.end(), binary.begin(), binary.end());
    return out;
}

bool decode_program_cache(const std::vector<uint8_t>& data, const std::string& driver,
                          const std::string& identity, std::vector<uint8_t>& binary) {
    if (data.size() < kHeaderBytes || data.size() > kMaxProgramCacheBytes || std::memcmp(data.data(), kMagic, 8))
        return false;
    const size_t driver_bytes = size_t(read_integer(data, 8, 4));
    const size_t identity_bytes = size_t(read_integer(data, 12, 4));
    const size_t binary_bytes = size_t(read_integer(data, 16, 4));
    if (!valid_sizes(driver_bytes, identity_bytes, binary_bytes) || read_integer(data, 20, 4) != 0 ||
        driver_bytes != driver.size() || identity_bytes != identity.size()) return false;
    const size_t binary_offset = kHeaderBytes + driver_bytes + identity_bytes;
    if (data.size() != binary_offset + binary_bytes) return false;
    if (std::memcmp(data.data() + kHeaderBytes, driver.data(), driver_bytes) ||
        std::memcmp(data.data() + kHeaderBytes + driver_bytes, identity.data(), identity_bytes)) return false;
    if (hash_bytes(kOffsetBasis, data.data() + binary_offset, binary_bytes) != read_integer(data, 24, 8)) return false;
    binary.assign(data.begin() + binary_offset, data.end());
    return true;
}

bool valid_vita_program_metadata(const std::vector<uint8_t>& binary, const BinaryShader& shader) {
    // Vita3K gxm/types.h SceGxmProgram/SceGxmProgramParameter documents this GXP wire layout;
    // see the source link and archive evidence in Vita notes section 2. Parse bytes, never cast unaligned input.
    constexpr size_t kProgramHeaderBytes = 156, kParameterBytes = 16;
    if (shader.program_offset > binary.size() || shader.program_bytes > binary.size() - shader.program_offset ||
        shader.program_bytes < kProgramHeaderBytes || shader.indices_offset > binary.size() ||
        shader.matrix_count > (binary.size() - shader.indices_offset) / 4) return false;
    const size_t base = shader.program_offset;
    if (std::memcmp(binary.data() + base, "GXP\0", 4)) return false;
    const size_t program_bytes = size_t(read_integer(binary, base + 8, 4));
    if (program_bytes < kProgramHeaderBytes || program_bytes > shader.program_bytes) return false;
    const size_t count = size_t(read_integer(binary, base + 36, 4));
    const size_t relative_table = size_t(read_integer(binary, base + 40, 4));
    if (relative_table > program_bytes - 40) return false;
    const size_t table = 40 + relative_table;
    if (count && (table < kProgramHeaderBytes || count > (program_bytes - table) / kParameterBytes)) return false;
    for (size_t i = 0; i < shader.matrix_count; ++i)
        if (read_integer(binary, shader.indices_offset + i * 4, 4) >= count) return false;
    for (size_t i = 0; i < count; ++i) {
        const size_t parameter = table + i * kParameterBytes;
        const uint64_t raw = read_integer(binary, base + parameter, 4);
        // Name offsets are signed and relative to their parameter, and may point backwards to shared strings.
        const int64_t relative_name = raw < 0x80000000ull ? int64_t(raw) : int64_t(raw) - 0x100000000ll;
        const int64_t name = int64_t(parameter) + relative_name;
        if (name < 0 || uint64_t(name) >= program_bytes ||
            !std::memchr(binary.data() + base + size_t(name), 0, program_bytes - size_t(name))) return false;
    }
    return true;
}

bool split_vita_program_binary(const std::vector<uint8_t>& binary, VitaProgramBinary& out) {
    // Installed exporter glGetProgramBinary +0x1A..0x30: 4-byte highest index and 128 attribute bytes.
    constexpr size_t kPrefixBytes = 132;
    if (binary.size() < kPrefixBytes || binary.size() > kMaxProgramBinaryBytes || read_integer(binary, 0, 4) > 16)
        return false;
    size_t cursor = kPrefixBytes;
    VitaProgramBinary result;
    if (!shader(binary, cursor, result.vertex) || !shader(binary, cursor, result.fragment) || cursor != binary.size())
        return false;
    out = result;
    return true;
}
}  // namespace rhi::gles2
