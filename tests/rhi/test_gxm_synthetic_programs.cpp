#include <doctest/doctest.h>
#include "../support/psp2cgc.h"
#include "gxm/m17/bank_format.h"

#include <cmath>
#include <fstream>
#include <regex>
#include <set>
#include <sstream>
#include <string>
#include <vector>

// M17-D9, D10, D11, D13, D4a and plan Task 20: the five synthetic programs that no key names (present vertex and
// fragment, clear vertex and fragment, the magenta miss fragment). They are Cg from the repository; the bank builder
// compiles them with psp2cgc and stores them in the bank header's synthetic slots (bank_format.h). Their behaviour on
// the GPU is checked by the device fixtures (plan Tasks 27 and 31); here the sources are checked as text, for the
// interface the execution core binds, and compiled with psp2cgc when the SDK is present (JSRF_PSP2CGC).
using namespace rhi::gxm::m17;

namespace {

const SyntheticProgram kAll[] = {SyntheticProgram::PresentVertex, SyntheticProgram::PresentFragment,
                                 SyntheticProgram::ClearVertex, SyntheticProgram::ClearFragment,
                                 SyntheticProgram::MagentaFragment};

std::string read_text(const std::string& relative_path) {
    std::ifstream in(std::string(JSRF_SOURCE_DIR) + "/" + relative_path, std::ios::binary);
    std::ostringstream text;
    text << in.rdbuf();
    return text.str();
}

// The source with its comments removed, so a comment that mentions a semantic or a function is not mistaken for code.
std::string code_of(const std::string& source) {
    std::string out = std::regex_replace(source, std::regex(R"(/\*[\s\S]*?\*/)"), " ");
    return std::regex_replace(out, std::regex(R"(//[^\n]*)"), " ");
}

std::string code(SyntheticProgram program) { return code_of(read_text(synthetic_source(program).path)); }

// Every TEXCOORD index a program declares as a parameter of main: the outputs of a vertex program (`out` parameters)
// or the inputs of a fragment program (parameters that are not `out`).
std::set<int> texcoords(const std::string& source, bool outputs) {
    std::set<int> indices;
    const std::regex parameter(R"((out\s+)?\w+\s+\w+\s*:\s*TEXCOORD(\d+)(?:_HALF)?)");
    for (auto it = std::sregex_iterator(source.begin(), source.end(), parameter); it != std::sregex_iterator(); ++it)
        if ((*it)[1].matched == outputs) indices.insert(std::stoi((*it)[2]));
    return indices;
}

bool contiguous_from_zero(const std::set<int>& indices) {
    int expected = 0;
    for (int index : indices)
        if (index != expected++) return false;
    return true;
}

bool contains(const std::string& text, const std::string& part) { return text.find(part) != std::string::npos; }

// Round to the nearest value a half-precision float holds (11 significant bits), to bound the clear colour's error if
// the compiler keeps it in half registers.
double round_to_half(double value) {
    if (value == 0.0) return 0.0;
    int exponent = 0;
    const double fraction = std::frexp(value, &exponent);  // value = fraction * 2^exponent, 0.5 <= fraction < 1
    return std::ldexp(std::nearbyint(std::ldexp(fraction, 11)), exponent - 11);
}

}  // namespace

TEST_CASE("GXM synthetic programs: every program has a source file in the repository and the right profile") {
    std::set<std::string> paths;
    for (SyntheticProgram program : kAll) {
        const SyntheticSource source = synthetic_source(program);
        INFO(synthetic_name(program));
        CHECK(paths.insert(source.path).second);
        CHECK(std::string(source.path).rfind("libs/rhi/src/gxm/m17/shaders/", 0) == 0);
        CHECK_FALSE(read_text(source.path).empty());
        const bool vertex = std::string(source.path).find(".vert.cg") != std::string::npos;
        CHECK(std::string(source.profile) == (vertex ? "sce_vp_psp2" : "sce_fp_psp2"));
    }
    CHECK(paths.size() == kSyntheticProgramCount);
    CHECK(std::string(synthetic_source(SyntheticProgram::PresentVertex).path) ==
          "libs/rhi/src/gxm/m17/shaders/present.vert.cg");
    CHECK(std::string(synthetic_source(SyntheticProgram::PresentFragment).path) ==
          "libs/rhi/src/gxm/m17/shaders/present.frag.cg");
    CHECK(std::string(synthetic_source(SyntheticProgram::ClearVertex).path) ==
          "libs/rhi/src/gxm/m17/shaders/clear.vert.cg");
    CHECK(std::string(synthetic_source(SyntheticProgram::ClearFragment).path) ==
          "libs/rhi/src/gxm/m17/shaders/clear.frag.cg");
    CHECK(std::string(synthetic_source(SyntheticProgram::MagentaFragment).path) ==
          "libs/rhi/src/gxm/m17/shaders/magenta.frag.cg");
}

TEST_CASE("GXM synthetic programs: every source is in the build identity's emitter list") {
    // A bank whose synthetic programs came from an older source must be refused (spec M17-D10, plan Task 21).
    const std::string list = read_text("libs/rhi/cmake/gxm_build_identity.cmake");
    for (SyntheticProgram program : kAll) {
        INFO(synthetic_name(program));
        CHECK(contains(list, std::string("  ") + synthetic_source(program).path));
    }
}

TEST_CASE("GXM synthetic programs: the present vertex program passes the position and the texture coordinate") {
    // M17-D13: the 640x480 back buffer is sampled with the control words' bilinear filter and clamp (the texture's own
    // state, not the shader's) over the centred 725x544 rectangle; the rectangle is the geometry of plan Task 27. The
    // program does no arithmetic, so what it draws is exactly the vertices' position and uv.
    const std::string vertex = code(SyntheticProgram::PresentVertex);
    CHECK(contains(vertex, "float4 position : ATTR0"));
    CHECK(contains(vertex, "float2 uv : ATTR1"));
    CHECK(contains(vertex, "out float4 clip : POSITION"));
    CHECK(contains(vertex, "out float2 coordinates : TEXCOORD0"));
    CHECK(contains(vertex, "clip = position;"));
    CHECK(contains(vertex, "coordinates = uv;"));
    CHECK(texcoords(vertex, true) == std::set<int>{0});
}

TEST_CASE("GXM synthetic programs: the present fragment program samples TEXCOORD0 on unit 0") {
    const std::string fragment = code(SyntheticProgram::PresentFragment);
    CHECK(contains(fragment, "float2 coordinates : TEXCOORD0"));
    CHECK(contains(fragment, "uniform sampler2D source : TEXUNIT0"));
    CHECK(contains(fragment, "return tex2D(source, coordinates);"));
    CHECK(texcoords(fragment, false) == std::set<int>{0});
    // No filter, bias or scale in the shader: filtering and addressing come from the control words (M17-D9).
    CHECK_FALSE(contains(fragment, "tex2Dlod"));
    CHECK_FALSE(contains(fragment, "tex2Dbias"));
}

TEST_CASE("GXM synthetic programs: the clear programs carry byte/255 colour from an attribute to the target") {
    // M17-D4a: the clear is geometry, a no-blend fragment program writing all four channels, with the colour supplied
    // as exact byte/255 floats so that the stored bytes equal to_byte(rgba). So the vertex program copies its colour
    // attribute to a full-precision TEXCOORD (a COLOR varying is quantised to 8 bits in the parameter buffer), and the
    // fragment program returns it untouched.
    const std::string vertex = code(SyntheticProgram::ClearVertex);
    CHECK(contains(vertex, "float4 position : ATTR0"));
    CHECK(contains(vertex, "float4 colour : ATTR1"));
    CHECK(contains(vertex, "out float4 clip : POSITION"));
    CHECK(contains(vertex, "out float4 fill : TEXCOORD0"));
    CHECK(contains(vertex, "clip = position;"));
    CHECK(contains(vertex, "fill = colour;"));
    CHECK(texcoords(vertex, true) == std::set<int>{0});

    const std::string fragment = code(SyntheticProgram::ClearFragment);
    CHECK(contains(fragment, "float4 fill : TEXCOORD0"));
    CHECK(contains(fragment, "return fill;"));
    CHECK(texcoords(fragment, false) == std::set<int>{0});
    // The colour reaches the target unchanged: no arithmetic, no sampling, no discard, so the program loses nothing
    // when a depth-only clear disables it (M17 spec, GXM traps).
    CHECK_FALSE(contains(fragment, "tex2D"));
    CHECK_FALSE(contains(fragment, "discard"));
    CHECK_FALSE(contains(fragment, "*"));
}

TEST_CASE("GXM synthetic programs: a byte/255 colour survives the float and half paths to its byte") {
    // The backend writes colour = byte / 255.0f per vertex; the target stores UCHAR4, which rounds colour * 255 to the
    // nearest byte. The error stays under half a byte even in half precision, which the compiler may choose for the
    // output register (SDK guide: the default COLOR0 output is half4).
    for (int byte = 0; byte < 256; ++byte) {
        INFO("byte " << byte);
        const float colour = float(byte) / 255.0f;
        CHECK(std::nearbyint(double(colour) * 255.0) == byte);
        CHECK(std::nearbyint(round_to_half(double(colour)) * 255.0) == byte);
    }
}

TEST_CASE("GXM synthetic programs: the magenta miss fragment writes (1, 0, 1, 1)") {
    // M17-D11: the miss fragment runs on the draw's own vertex program, so it reads no interpolant at all.
    const std::string fragment = code(SyntheticProgram::MagentaFragment);
    CHECK(contains(fragment, "float4 main() : COLOR0"));
    CHECK(contains(fragment, "return float4(1.0, 0.0, 1.0, 1.0);"));
    CHECK(texcoords(fragment, false).empty());
    CHECK_FALSE(contains(fragment, "tex2D"));
}

TEST_CASE("GXM synthetic programs: vertex programs write one contiguous TEXCOORD range from TEXCOORD0") {
    // M17-D9 (interpolants): fragment programs are patched without a vertex program, which the patcher allows only for
    // a range starting at TEXCOORD0 with no gap (SDK guide, shader patcher). The fragment inputs of a pair lie inside
    // the range its vertex program writes.
    for (SyntheticProgram program : {SyntheticProgram::PresentVertex, SyntheticProgram::ClearVertex}) {
        INFO(synthetic_name(program));
        const std::set<int> written = texcoords(code(program), true);
        CHECK_FALSE(written.empty());
        CHECK(contiguous_from_zero(written));
        CHECK(texcoords(code(program), false).empty());
    }
    const std::set<int> present_written = texcoords(code(SyntheticProgram::PresentVertex), true);
    const std::set<int> clear_written = texcoords(code(SyntheticProgram::ClearVertex), true);
    for (int index : texcoords(code(SyntheticProgram::PresentFragment), false))
        CHECK(present_written.count(index) == 1);
    for (int index : texcoords(code(SyntheticProgram::ClearFragment), false)) CHECK(clear_written.count(index) == 1);
    for (SyntheticProgram program : {SyntheticProgram::PresentFragment, SyntheticProgram::ClearFragment,
                                     SyntheticProgram::MagentaFragment}) {
        INFO(synthetic_name(program));
        CHECK(contiguous_from_zero(texcoords(code(program), false)));
    }
}

TEST_CASE("GXM synthetic programs: psp2cgc compiles every source at -O3") {
    bool ran = false;
    for (SyntheticProgram program : kAll) {
        const SyntheticSource source = synthetic_source(program);
        INFO(synthetic_name(program) << " (" << source.path << ")");
        const auto result = test_support::compile_cg(read_text(source.path), source.profile, {"-O3"});
        if (!result.ran) continue;
        ran = true;
        CHECK_MESSAGE(result.ok, result.output);
    }
    if (!ran) MESSAGE("JSRF_PSP2CGC is not set: psp2cgc compile checks skipped");
}
