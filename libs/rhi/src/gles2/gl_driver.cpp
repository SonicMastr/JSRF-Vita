#include "gles2/gl_driver.h"

#include <cctype>
#include <cstdlib>
#include <cstring>
#include <vector>

#include "gles2/gl_api.h"
#include "gles2_shaders.h"   // generated in the build tree by libs/rhi/cmake/embed_glsl.cmake

namespace rhi::gles2 {
namespace {

// The vec4 slots one uniform of GLSL type `type` takes (GLSL ES 1.00 Appendix A §7: a float or vector takes a row of
// four components, a mat4 four rows); samplers take none.
int vectors_of(const std::string& type) {
    if (type == "mat4") return 4;
    if (type == "mat3") return 3;
    if (type == "mat2") return 2;
    if (type.rfind("sampler", 0) == 0) return 0;
    return 1;   // float, int, bool and their vectors
}

bool is_name_char(char c) {
    return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_';
}

// The words of `line` up to its first ';' or "//": identifiers, and the array lengths in [] as their own words.
std::vector<std::string> words(const std::string& line) {
    std::vector<std::string> out;
    std::string word;
    for (size_t i = 0; i < line.size(); ++i) {
        const char c = line[i];
        if (c == ';' || (c == '/' && i + 1 < line.size() && line[i + 1] == '/')) break;
        if (is_name_char(c)) {
            word += c;
            continue;
        }
        if (!word.empty()) out.push_back(word);
        word.clear();
        if (c == '[' || c == ']' || c == ',') out.push_back(std::string(1, c));
    }
    if (!word.empty()) out.push_back(word);
    return out;
}

}  // namespace

int uniform_vectors(const char* source) {
    int total = 0;
    const char* at = source;
    while (at && *at) {
        const char* end = std::strchr(at, '\n');
        const std::string line(at, end ? size_t(end - at) : std::strlen(at));
        at = end ? end + 1 : nullptr;
        // A declaration: "uniform <type> <name>[<length>], <name> ...;" (no precision qualifiers in these sources).
        const std::vector<std::string> w = words(line);
        if (w.size() < 3 || w[0] != "uniform") continue;
        const int each = vectors_of(w[1]);
        for (size_t i = 2; i < w.size(); ++i) {
            if (w[i] == "," || w[i] == "]") continue;
            if (w[i] == "[" && i + 1 < w.size()) {
                // The name before it counted 1; an array counts its length.
                total += each * (std::atoi(w[i + 1].c_str()) - 1);
                ++i;
                continue;
            }
            total += each;
        }
    }
    return total;
}

int combiner_fragment_vectors() {
    // The fragment program as Programs::link_fixed assembles it (programs.cpp): common, the alpha test, the combiners.
    using namespace generated;
    return uniform_vectors(kCommon) + uniform_vectors(kAlphaTest) + uniform_vectors(kCombinersFrag);
}

std::string check_driver(const DriverTraits& traits, const char* extensions, int max_fragment_vectors) {
    // What the backend needs beyond OpenGL ES 2.0 itself (gl_api.h lists the values): S3TC for the BC1 and BC2
    // textures, a packed depth-stencil renderbuffer for every depth target, and GL_MIN / GL_MAX for D3DBLENDOP_MIN and
    // MAX, which vitaGL implements without listing.
    std::vector<const char*> required = {"GL_EXT_texture_compression_s3tc", "GL_OES_packed_depth_stencil"};
    if (traits.advertises_blend_minmax) required.push_back("GL_EXT_blend_minmax");
    for (const char* name : required) {
        if (!gl::has_extension(extensions, name)) return std::string("the OpenGL ES 2.0 driver lacks ") + name;
    }
    const int needed = combiner_fragment_vectors();
    if (traits.reports_fragment_uniform_limit && max_fragment_vectors < needed) {
        return "the OpenGL ES 2.0 driver lacks fragment uniform vectors: it has " +
               std::to_string(max_fragment_vectors) + ", the combiner program needs " + std::to_string(needed);
    }
    return "";
}

}  // namespace rhi::gles2
