#include <xshader/native_vertex.h>
#include <fstream>
#include <iostream>
#include "native_fixtures.h"

int main(int argc, char** argv) {
    if (argc != 2) return 2;
    std::ofstream file(argv[1], std::ios::binary | std::ios::trunc);
    if (!file) return 1;
    file << "// Generated only from tests/xshader/native_fixtures.h; no game code.\n"
            "#include <xshader/native_vertex.h>\n#include <xshader/vertex_math.h>\n"
            "namespace xshader {\nnamespace {\n";
    const auto programs = xshader_test::native_fixtures();
    if (programs.empty()) return 1;
    for (size_t i = 0; i < programs.size(); ++i) {
        std::string source, reason;
        if (!xshader::build_native_vertex(programs[i], "nv_fixture_" + std::to_string(i), source, reason)) {
            std::cerr << reason << '\n'; return 1;
        }
        file << source;
    }
    file << "} // namespace\nNativeVertexKernel native_fixture_kernel(size_t index) {\n"
            "    static const NativeVertexKernel kernels[] = {\n";
    for (size_t i = 0; i < programs.size(); ++i) file << "&nv_fixture_" << i << ",\n";
    file << "};\nreturn index < sizeof kernels / sizeof kernels[0] ? kernels[index] : nullptr;\n}\n"
            "} // namespace xshader\n";
    return file ? 0 : 1;
}
