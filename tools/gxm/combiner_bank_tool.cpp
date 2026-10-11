// Offline native Cg emission from the complete M16-D2 structural key.
#include "gxm/combiner_bank.h"
#include <fstream>
#include <iostream>
#include <iterator>
#include <vector>

int main(int argc, char** argv) {
    if (argc!=4 || std::string(argv[1])!="--emit") {
        std::cerr << "usage: gxm_combiner_generator --emit material.key output.cg\n";
        return 2;
    }
    std::ifstream input(argv[2],std::ios::binary);
    const std::vector<unsigned char> data{std::istreambuf_iterator<char>(input),{}};
    rhi::GxmCombinerKey key{};
    if (!input || input.bad() || data.size()!=key.size()*4) {
        std::cerr << "invalid complete combiner key length\n"; return 2;
    }
    for (size_t i=0;i<key.size();++i) {
        const auto* bytes=data.data()+i*4;
        key[i]=uint32_t(bytes[0])|uint32_t(bytes[1])<<8|uint32_t(bytes[2])<<16|uint32_t(bytes[3])<<24;
    }
    std::string source,reason;
    if (!rhi::gxm::build_combiner_cg(key,source,reason)) {
        std::cerr << reason << '\n'; return 2;
    }
    std::ofstream output(argv[3],std::ios::binary|std::ios::trunc);
    if (!output || !output.write(source.data(),std::streamsize(source.size()))) {
        std::cerr << "cannot write native combiner source\n"; return 2;
    }
    return 0;
}
