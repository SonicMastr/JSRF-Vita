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
