// The PS Vita acceptance path of --renderer gxm (M17-D22), run on a desktop. A Vita build compiles host_common with
// JSRF_RHI_GXM_AVAILABLE; a desktop build does not, so this test-only translation unit defines it before including
// cli.h, which turns the definition into JSRF_CLI_GXM_AVAILABLE, and hands that to the parser's own entry point.
#define JSRF_RHI_GXM_AVAILABLE 1
#include <doctest/doctest.h>

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

#include "cli.h"
#include "gxm_options.h"

static_assert(JSRF_CLI_GXM_AVAILABLE, "the forced definition must reach the parser's availability flag");

namespace {
std::optional<host::Options> parse_as_vita(std::vector<std::string> args, std::string& err) {
    std::vector<char*> argv;
    for (std::string& a : args) argv.push_back(a.data());
    return host::parse_cli_with_gxm(int(argv.size()), argv.data(), "app0:", JSRF_CLI_GXM_AVAILABLE, err);
}
}  // namespace

TEST_CASE("M17-D22 (Vita build): --renderer gxm parses and the options reach GpuOptions") {
    std::string err;
    auto options = parse_as_vita({"jsrf", "--xbe", "d.xbe", "--renderer", "gxm"}, err);
    REQUIRE_MESSAGE(bool(options), err);
    CHECK(options->renderer == host::Renderer::Gxm);
    CHECK_FALSE(options->gxm_strict_bank);

    options = parse_as_vita({"jsrf", "--xbe", "d.xbe", "--renderer", "gxm", "--gxm-strict-bank", "--gxm-gles2-compat",
                             "--gxm-bank", "ux0:data/b.bin", "--gxm-miss-file", "ux0:data/m.txt",
                             "--gxm-quantize-lod-bias", "--gxm-half-chains", "--gxm-drop-depth-store",
                             "--gxm-alpha-one-targets"}, err);
    REQUIRE_MESSAGE(bool(options), err);
    rhi::GpuOptions gpu;
    host::apply_gxm_options(*options, gpu);
    CHECK(gpu.gxm_strict_bank);
    CHECK(gpu.gxm_gles2_compat);
    CHECK(gpu.gxm_bank_path == "ux0:data/b.bin");
    CHECK(gpu.gxm_miss_path == "ux0:data/m.txt");
    CHECK(gpu.gxm_quantize_lod_bias);
    CHECK(gpu.gxm_half_chains);
    CHECK(gpu.gxm_drop_depth_store);
    CHECK(gpu.gxm_alpha_one_targets);

    // The flags may come before the renderer (an option file lists them in any order).
    options = parse_as_vita({"jsrf", "--xbe", "d.xbe", "--gxm-half-chains", "--renderer", "gxm"}, err);
    REQUIRE_MESSAGE(bool(options), err);
    CHECK(options->gxm_half_chains);
}

TEST_CASE("M17-D22 (Vita build): gxm refuses --gpu-vertices and a value-less bank path") {
    std::string err;
    CHECK_FALSE(parse_as_vita({"jsrf", "--xbe", "d.xbe", "--renderer", "gxm", "--gpu-vertices"}, err));
    CHECK(err == "--gpu-vertices requires --renderer gles2 (gxm always runs NV2A vertices on the GPU)");
    CHECK_FALSE(parse_as_vita({"jsrf", "--xbe", "d.xbe", "--renderer", "gxm", "--gxm-bank"}, err));
    CHECK(err == "--gxm-bank needs a path");
    CHECK_FALSE(parse_as_vita({"jsrf", "--xbe", "d.xbe", "--renderer", "vulkan"}, err));
    CHECK(err == "--renderer needs sdlgpu, gles2, null or gxm");
    CHECK_FALSE(parse_as_vita({"jsrf", "--xbe", "d.xbe", "--renderer", "gles2", "--gxm-strict-bank"}, err));
    CHECK(err == "--gxm-strict-bank requires --renderer gxm");
}

TEST_CASE("M17-D22: the same command line on a PC build is refused through the parser's entry point") {
    std::vector<std::string> args{"jsrf", "--xbe", "d.xbe", "--renderer", "gxm"};
    std::vector<char*> argv;
    for (std::string& a : args) argv.push_back(a.data());
    std::string err;
    CHECK_FALSE(host::parse_cli_with_gxm(int(argv.size()), argv.data(), "C:/jsrf/bin", false, err));
    CHECK(err == "--renderer gxm is PS Vita only");
}
