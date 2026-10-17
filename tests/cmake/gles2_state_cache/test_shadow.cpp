#include "gles2/program_binding_cache.h"
#include "gles2/pipeline_cache.h"
#include <array>
#include <iostream>
#include <stdexcept>
#include <vector>

using namespace rhi;
using namespace rhi::gles2;
namespace {
std::vector<gl::GLuint> bindings;
void require(bool condition) { if (!condition) throw std::runtime_error("cache owner/field/order/reset mismatch"); }
void RHI_GL_APIENTRY bind(gl::GLuint program) { bindings.push_back(program); }
void program_shadow() {
    gl::Functions functions{}; functions.UseProgram = bind;
    gl::Functions other_functions = functions;
    int context = 0, other_context = 0;
    ProgramBindingCache cache;
    cache.bind(functions, &context, 7); cache.bind(functions, &context, 7);
    require(bindings == (JSRF_GLES2_STATE_CACHE ? std::vector<gl::GLuint>{7} : std::vector<gl::GLuint>{7,7}));
    bindings.clear();
    cache.bind(functions, &context, 8); cache.bind(functions, &context, 7);
    cache.bind(functions, &other_context, 7); cache.bind(other_functions, &other_context, 7);
    cache.invalidate(); cache.bind(other_functions, &other_context, 7);
    cache.bind(other_functions, &other_context, 0); cache.bind(other_functions, &other_context, 7);
    require(bindings == std::vector<gl::GLuint>({8,7,7,7,7,0,7}));
    // A newly constructed owner has no admission, even at a reused address.
    cache = {}; bindings.clear(); cache.bind(other_functions, &other_context, 7);
    require(bindings == std::vector<gl::GLuint>{7});
}
void pipeline_shadow() {
    gl::Functions functions{}, other_functions{};
    int context = 0, other_context = 0;
    PipelineCache cache;
    PipelineState original;
    original.blend_enable = original.depth_enable = original.stencil.enable = true;
    original.cull = CullMode::Back;
    unsigned applications = 0;
    const auto apply = [&](const PipelineState& state) {
        cache.apply(functions, &context, state, [&] { ++applications; });
    };
    apply(original); apply(original);
    require(applications == (JSRF_GLES2_STATE_CACHE ? 1u : 2u));
    std::array<PipelineState,18> changed;
    changed.fill(original);
    changed[0].blend_enable = false; changed[1].src = BlendFactor::SrcAlpha;
    changed[2].dst = BlendFactor::One; changed[3].blend_op = BlendOp::Max;
    changed[4].color_write_mask = 3; changed[5].depth_enable = false;
    changed[6].depth_func = CompareFunc::Greater; changed[7].depth_write = false;
    changed[8].stencil.enable = false; changed[9].stencil.func = CompareFunc::Less;
    changed[10].stencil.ref = 12; changed[11].stencil.read_mask = 3;
    changed[12].stencil.write_mask = 4; changed[13].stencil.fail = StencilOp::Replace;
    changed[14].stencil.depth_fail = StencilOp::IncrementWrap;
    changed[15].stencil.pass = StencilOp::Invert; changed[16].cull = CullMode::Front;
    changed[17].front_face = FrontFace::CounterClockwise;
    for (const auto& state : changed) {
        const unsigned prior = applications;
        apply(state); apply(original);
        require(applications == prior + 2); // Every named field and A->B->A order must miss.
    }
    unsigned prior = applications;
    cache.apply(functions, &other_context, original, [&] { ++applications; });
    cache.apply(other_functions, &other_context, original, [&] { ++applications; });
    cache.invalidate(); cache.apply(other_functions, &other_context, original, [&] { ++applications; });
    require(applications == prior + 3);
    cache = {}; prior = applications;
    cache.apply(other_functions, &other_context, original, [&] { ++applications; });
    require(applications == prior + 1);
}
}
int main() {
    try { program_shadow(); pipeline_shadow(); }
    catch (const std::exception& error) { std::cerr << "FAIL " << error.what() << '\n'; return 1; }
    std::cout << "PASS all18 pipeline fields, A-B-A, zero binding, owner/context/functions/reset; cache=" << JSRF_GLES2_STATE_CACHE << '\n';
}
