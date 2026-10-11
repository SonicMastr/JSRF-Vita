// M16-D8: host-only offline generation. Scan hits never admit a runtime draw;
// the static bank matches the complete XVS word sequence (M3b facts section 3).
#include "gxm/vertex_bank.h"
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <set>
#include <stdexcept>

namespace {
using Bytes = std::vector<unsigned char>;
Bytes read(const std::filesystem::path& path) {
    std::ifstream input(path, std::ios::binary);
    if (!input) throw std::runtime_error("cannot read input");
    Bytes bytes{std::istreambuf_iterator<char>(input), {}};
    if (input.bad()) throw std::runtime_error("input read failed");
    return bytes;
}
uint32_t word(const Bytes& bytes, size_t at) {
    return uint32_t(bytes[at]) | uint32_t(bytes[at+1]) << 8 |
        uint32_t(bytes[at+2]) << 16 | uint32_t(bytes[at+3]) << 24;
}
std::vector<uint32_t> words(const Bytes& bytes) {
    if (bytes.size() < 4 || bytes.size()%4 || (word(bytes,0)&0xffff) != 0x2078 ||
        bytes.size()/4 != 1+4*size_t(word(bytes,0)>>16) || !(word(bytes,0)>>16))
        throw std::runtime_error("invalid complete XVS microcode");
    std::vector<uint32_t> result(bytes.size()/4);
    for (size_t i=0; i<result.size(); ++i) result[i] = word(bytes,i*4);
    return result;
}
std::string source(const std::vector<uint32_t>& code) {
    xshader::Program program; xshader::VertexCg cg; std::string reason;
    if (!xshader::decode(code.data(),code.size(),program,reason) ||
        !rhi::gxm::build_vertex_cg(program,cg,reason)) throw std::runtime_error(reason);
    return cg.source;
}
void write(const std::filesystem::path& path, const std::string& data) {
    std::ofstream output(path,std::ios::binary|std::ios::trunc);
    if (!output || !output.write(data.data(),std::streamsize(data.size())))
        throw std::runtime_error("cannot write generated file");
}
void scan(const std::filesystem::path& input, const std::filesystem::path& directory) {
    const auto bytes = read(input);
    if (bytes.size()<4 || std::string(bytes.begin(),bytes.begin()+4) != "XBEH")
        throw std::runtime_error("input is not an XBE");
    std::filesystem::create_directories(directory);
    std::set<std::vector<uint32_t>> seen;
    size_t count=0, rejected=0;
    for (size_t at=4; at+4<=bytes.size(); at+=4) {
        const auto header=word(bytes,at);
        if ((header&0xffff) != 0x2078 || !(header>>16)) continue;
        const size_t length=1+4*size_t(header>>16);
        if (length>(bytes.size()-at)/4) continue;
        const Bytes record(bytes.begin()+at,bytes.begin()+at+length*4);
        const auto code=words(record);
        if (!seen.insert(code).second) continue;
        std::string cg;
        try { cg=source(code); }
        catch (const std::runtime_error&) { ++rejected; continue; }
        const auto number=std::to_string(count++);
        const auto name="vertex_"+std::string(number.size()<4 ? 4-number.size() : 0,'0')+number;
        write(directory/(name+".words"),std::string(record.begin(),record.end()));
        write(directory/(name+".vert.cg"),cg);
        std::cout << name << '\n';
    }
    if (!count) throw std::runtime_error("no supported XVS programs found");
    std::cerr << "native GXM sources: " << count << " distinct programs; " << rejected
        << " rejected candidates retain CPU fallback\n";
}
} // namespace

int main(int argc, char** argv) {
    if (argc != 4 || (std::string(argv[1]) != "--scan" && std::string(argv[1]) != "--emit")) {
        std::cerr << "usage: gxm_vertex_generator --scan default.xbe output-directory\n"
                     "       gxm_vertex_generator --emit input.words output.vert.cg\n";
        return 2;
    }
    try {
        if (std::filesystem::absolute(argv[2]).lexically_normal() ==
            std::filesystem::absolute(argv[3]).lexically_normal())
            throw std::runtime_error("input and output must differ");
        if (std::string(argv[1]) == "--scan") scan(argv[2],argv[3]);
        else write(argv[3],source(words(read(argv[2]))));
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n'; return 1;
    }
    return 0;
}
