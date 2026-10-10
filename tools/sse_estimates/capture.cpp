// Own hardware measurements, not game data. M15-D12; Intel SDM RCPSS/RSQRTSS defines the exceptional inputs.
// AMD and Intel may use different estimate tables. Capture on the CPU that produces the PC hash reference.
#include <game/sse_estimates.h>
#include <xmmintrin.h>
#include <array>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <sstream>
#include <string>

namespace {
using ReciprocalTable = std::array<uint16_t, 4096>;
using RootTable = std::array<uint16_t, 8192>;
uint32_t hardware(uint32_t input, bool root) {
    float x;
    std::memcpy(&x, &input, sizeof x);
    const float y = _mm_cvtss_f32(root ? _mm_rsqrt_ss(_mm_set_ss(x)) : _mm_rcp_ss(_mm_set_ss(x)));
    uint32_t result;
    std::memcpy(&result, &y, sizeof result);
    return result;
}
bool check(uint32_t input, const ReciprocalTable& reciprocal, const RootTable& root) {
    const uint32_t actual[] = {game::detail::sse_reciprocal_bits(input, reciprocal.data()),
                              game::detail::sse_rsqrt_bits(input, root.data())};
    for (unsigned op = 0; op < 2; ++op) {
        const uint32_t expected = hardware(input, op == 1);
        if (actual[op] != expected) {
            std::fprintf(stderr, "SSE profile unsupported: %s input %08x: table %08x, hardware %08x\n",
                         op ? "rsqrt" : "rcp", input, actual[op], expected);
            return false;
        }
    }
    return true;
}
template <size_t N>
void emit(std::ostream& out, const char* name, const std::array<uint16_t, N>& table) {
    out << "inline constexpr uint16_t " << name << "[" << N << "] = {\n";
    for (size_t i = 0; i < N; ++i) {
        if (i % 16 == 0) out << "    ";
        out << table[i] << ',';
        out << (i % 16 == 15 ? '\n' : ' ');
    }
    out << "};\n";
}
}
int main(int argc, char** argv) {
    if (argc != 2) { std::fprintf(stderr, "usage: sse-estimate-capture <profile.h>\n"); return 2; }
    ReciprocalTable reciprocal{};
    RootTable root{};
    for (uint32_t i = 0; i < reciprocal.size(); ++i) {
        reciprocal[i] = uint16_t((hardware(0x3f800000u | (i << 11), false) & 0x007fffffu) >> 11);
        root[i] = uint16_t((hardware(0x40000000u | (i << 11), true) & 0x007fffffu) >> 11);
        root[4096 + i] = uint16_t((hardware(0x3f800000u | (i << 11), true) & 0x007fffffu) >> 11);
    }
    // All mantissas in both exponent parities: verifies the discarded input and output bits, not just samples.
    for (uint32_t input = 0x3f800000u; input < 0x40800000u; ++input)
        if (!check(input, reciprocal, root)) return 1;
    // Every exponent, both signs, and both edges of every bin, including zero/subnormal/Inf/NaN boundaries.
    for (uint32_t exponent = 0; exponent < 256; ++exponent)
        for (uint32_t i = 0; i < 4096; ++i)
            for (uint32_t sign : {0u, 0x80000000u})
                for (uint32_t tail : {0u, 2047u})
                    if (!check(sign | (exponent << 23) | (i << 11) | tail, reciprocal, root)) return 1;

    std::ostringstream output;
    output << "#pragma once\n// Generated from this PC's verified SSE estimates (M15-D12); no game data.\n"
              "#include <cstdint>\nnamespace game::detail {\n";
    emit(output, "kSseReciprocalProfile", reciprocal);
    emit(output, "kSseRsqrtProfile", root);
    output << "}\n";
    const std::string contents = output.str();
    std::ifstream old(argv[1], std::ios::binary);
    const std::string existing{std::istreambuf_iterator<char>(old), std::istreambuf_iterator<char>()};
    if (existing != contents) {
        std::ofstream file(argv[1], std::ios::binary | std::ios::trunc);
        file << contents;
        file.close();
        if (!file) { std::fprintf(stderr, "cannot write SSE profile: %s\n", argv[1]); return 1; }
    }
    std::puts("SSE profile: every mantissa and exponent/bin edge matches this CPU; tables occupy 24 KiB");
    return 0;
}
