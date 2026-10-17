#include <doctest/doctest.h>
#include "gles2/program_cache.h"
using namespace rhi::gles2;

TEST_CASE("program cache: source and driver changes miss, corrupt and partial writes miss") {
    const std::vector<uint8_t> payload{1, 2, 3, 4};
    const auto encoded = encode_program_cache("driver", "source", payload);
    std::vector<uint8_t> restored{99};
    REQUIRE(decode_program_cache(encoded, "driver", "source", restored));
    CHECK(restored == payload);
    CHECK_FALSE(decode_program_cache(encoded, "driver", "changed", restored));
    CHECK_FALSE(decode_program_cache(encoded, "changed", "source", restored));
    for (size_t length = 0; length < encoded.size(); ++length) {
        const std::vector<uint8_t> partial(encoded.begin(), encoded.begin() + length);
        CHECK_FALSE(decode_program_cache(partial, "driver", "source", restored));
    }
    auto corrupt = encoded;
    corrupt.back() ^= 1;
    CHECK_FALSE(decode_program_cache(corrupt, "driver", "source", restored));
    CHECK(restored == payload);
    corrupt = encoded;
    corrupt.push_back(0);
    CHECK_FALSE(decode_program_cache(corrupt, "driver", "source", restored));
    CHECK(program_cache_key("driver", "source") != program_cache_key("driver", "changed"));
    CHECK(program_cache_key("driver", "source") != program_cache_key("changed", "source"));
}

namespace {
void append_word(std::vector<uint8_t>& bytes, uint32_t word) {
    for (unsigned shift = 0; shift < 32; shift += 8) bytes.push_back(uint8_t(word >> shift));
}
std::vector<uint8_t> framed_binary() {
    std::vector<uint8_t> result(132, 0);   // 4-byte highest index + 16 SDK attributes (8 bytes each)
    result[0] = 8;
    append_word(result, 16);              // vertex: one matrix index + eight synthetic GPU bytes
    append_word(result, 1);
    append_word(result, 3);
    append_word(result, 0x12345678);
    append_word(result, 0x87654321);
    append_word(result, 12);              // fragment: no matrices + eight synthetic GPU bytes
    append_word(result, 0);
    append_word(result, 0x12345678);
    append_word(result, 0x87654321);
    return result;
}
}
TEST_CASE("program cache: vitaGL framing rejects unbounded lengths and matrix counts") {
    const auto binary = framed_binary();
    VitaProgramBinary stages;
    REQUIRE(split_vita_program_binary(binary, stages));
    CHECK(stages.vertex.matrix_count == 1);
    CHECK(stages.vertex.program_offset == 144);
    CHECK(stages.vertex.program_bytes == 8);
    CHECK(stages.fragment.matrix_count == 0);
    CHECK(stages.fragment.program_bytes == 8);
    for (size_t length = 0; length < binary.size(); ++length)
        CHECK_FALSE(split_vita_program_binary({binary.begin(), binary.begin() + length}, stages));
    auto invalid = binary;
    invalid[0] = 17;
    CHECK_FALSE(split_vita_program_binary(invalid, stages));
    invalid = binary;
    for (size_t i = 132; i < 140; ++i) invalid[i] = 0xFF;
    CHECK_FALSE(split_vita_program_binary(invalid, stages));
    invalid = binary;
    invalid[136] = 0xFF;   // matrix count spills past its stage
    CHECK_FALSE(split_vita_program_binary(invalid, stages));
}

TEST_CASE("program cache: GPU metadata bounds parameter names and matrix indices before import") {
    // Synthetic GXP: fixed header, one 16-byte parameter and its NUL-terminated name.
    std::vector<uint8_t> bytes(180, 0);
    bytes[0] = 0;   // matrix index, preceding the GXP
    bytes[4] = 'G'; bytes[5] = 'X'; bytes[6] = 'P';
    bytes[12] = 176;  // declared program size, relative offset 8
    bytes[40] = 1;    // parameter count, relative offset 36
    bytes[44] = 116;  // relative parameter table: 40 + 116 = 156
    bytes[160] = 16;  // name is 16 bytes after its parameter
    bytes[176] = 'a';
    const BinaryShader shader{0, 1, 4, 176};
    REQUIRE(valid_vita_program_metadata(bytes, shader));
    auto invalid = bytes;
    invalid[0] = 1;
    CHECK_FALSE(valid_vita_program_metadata(invalid, shader));
    invalid = bytes; invalid[12] = 177;
    CHECK_FALSE(valid_vita_program_metadata(invalid, shader));
    invalid = bytes; invalid[40] = 2;
    CHECK_FALSE(valid_vita_program_metadata(invalid, shader));
    invalid = bytes; invalid[160] = 20;
    CHECK_FALSE(valid_vita_program_metadata(invalid, shader));
    invalid = bytes;
    for (size_t i = 176; i < invalid.size(); ++i) invalid[i] = 'a';
    CHECK_FALSE(valid_vita_program_metadata(invalid, shader));
    invalid = bytes; invalid[4] = 'x';
    CHECK_FALSE(valid_vita_program_metadata(invalid, shader));
    CHECK_FALSE(valid_vita_program_metadata(bytes, {0, 1, 4, 155}));
    CHECK_FALSE(valid_vita_program_metadata(bytes, {180, 1, 4, 176}));
    // Signed name offsets can point backwards to a shared name string.
    bytes[159] = 0;
    for (size_t i = 160; i < 164; ++i) bytes[i] = 0xFF;
    CHECK(valid_vita_program_metadata(bytes, shader));
}

// The Vita cache's driver string (M16 shader-cache namespace): the archive's SHA-256, the compiler settings and the
// build's optional cache tag (JSRF_VITA_SHADER_CACHE_TAG). Records made under one driver string never load under
// another, so each string must stay byte-exact.
TEST_CASE("program cache: the Vita driver string names the archive, the compiler and the cache tag") {
    const std::string archive = "2cfcb43d4e8625bd4bdfe84a2d28eab0b0c25120cf9e39b865c684be813fdcb5";
    // SHARK_OPT_SAFE is O1 (vitashark.h); fastmath, fastprecision and fastint as context_vita.cpp sets them.
    const std::string compiler = vita_compiler_identity(1, true, false, true);
    CHECK(compiler == "shark O1 fastmath=1 fastprecision=0 fastint=1");
    // No tag: exactly the string every earlier build used, so existing caches keep hitting.
    CHECK(vita_program_cache_driver(archive, compiler, "") ==
          "vitaGL program format v1 " + archive + " shark O1 fastmath=1 fastprecision=0 fastint=1");
    CHECK(vita_program_cache_driver(archive, compiler, "experiment") ==
          vita_program_cache_driver(archive, compiler, "") + " experiment");
    CHECK(program_cache_key(vita_program_cache_driver(archive, compiler, "experiment"), "source") !=
          program_cache_key(vita_program_cache_driver(archive, compiler, ""), "source"));
    // The tag that reaches the warm cache of the M16 devkit's legacy offline-seeded build (2cfcb43d archive): its
    // driver string, as that build's records hold it.
    const std::string legacy_tag =
        "offlineNv=qualifiedO3-runtimeO1 offlineFragment=qualifiedO3-runtimeO1 "
        "vitaShaRK=df24065e65098b2d1ac533760109ad4367573f28 "
        "archive=61744515a1ba61ce1a44aebc30a77716f5420bd7d1b7b6f1daf6ef9dfd948599 shader-association=ON";
    CHECK(vita_program_cache_driver(archive, compiler, legacy_tag) ==
          "vitaGL program format v1 2cfcb43d4e8625bd4bdfe84a2d28eab0b0c25120cf9e39b865c684be813fdcb5 shark O1 "
          "fastmath=1 fastprecision=0 fastint=1 offlineNv=qualifiedO3-runtimeO1 offlineFragment=qualifiedO3-runtimeO1 "
          "vitaShaRK=df24065e65098b2d1ac533760109ad4367573f28 "
          "archive=61744515a1ba61ce1a44aebc30a77716f5420bd7d1b7b6f1daf6ef9dfd948599 shader-association=ON");
}
