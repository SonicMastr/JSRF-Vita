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
                             "--gxm-quantize-lod-bias=on", "--gxm-half-chains=on", "--gxm-drop-depth-store=on",
                             "--gxm-alpha-one-targets=on", "--gxm-native-vertex-math=off", "--cache-opaque-scan=on",
                             "--gxm-display-queue", "4",
                             "--gxm-headroom-bytes", "8388608"}, err);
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
    CHECK_FALSE(gpu.gxm_native_vertex_math);   // spec M27-D2: on by default, so the test passes =off
    CHECK(gpu.cache_opaque_scan);
    CHECK(gpu.gxm_display_queue == 4u);
    CHECK(options->gxm_headroom_bytes == 8388608u);

    // The lever =off form clears a lever an earlier option turned on (the last one given wins).
    options = parse_as_vita({"jsrf", "--xbe", "d.xbe", "--renderer", "gxm", "--gxm-half-chains=on",
                             "--gxm-half-chains=off", "--cache-opaque-scan=off"}, err);
    REQUIRE_MESSAGE(bool(options), err);
    CHECK_FALSE(options->gxm_half_chains);
    CHECK_FALSE(options->cache_opaque_scan);

    // The options may come before the renderer (an option file lists them in any order), and a lever never takes
    // the next argument for a value.
    options = parse_as_vita({"jsrf", "--xbe", "d.xbe", "--gxm-half-chains=on", "--gxm-display-queue", "3",
                             "--renderer", "gxm"}, err);
    REQUIRE_MESSAGE(bool(options), err);
    CHECK(options->gxm_half_chains);
    CHECK(options->gxm_display_queue == 3u);
    CHECK(options->renderer == host::Renderer::Gxm);
}

TEST_CASE("M17-D22 (Vita build): --gxm-display-queue is 3 or 4 and the rest of the gxm options stay gxm-only") {
    std::string err;
    for (const char* bad : {"2", "5", "x"}) {
        CHECK_FALSE(parse_as_vita({"jsrf", "--xbe", "d.xbe", "--renderer", "gxm", "--gxm-display-queue", bad}, err));
        CHECK(err == "--gxm-display-queue needs 3 or 4");
    }
    auto options = parse_as_vita({"jsrf", "--xbe", "d.xbe", "--renderer", "gxm"}, err);
    REQUIRE_MESSAGE(bool(options), err);
    CHECK(options->gxm_display_queue == 3u);
    CHECK_FALSE(options->cache_opaque_scan);
    CHECK(options->gxm_headroom_bytes == 0u);
    // The held block does not depend on the renderer; the certificate cache works with gles2 and gxm.
    options = parse_as_vita({"jsrf", "--xbe", "d.xbe", "--renderer", "gles2", "--gxm-headroom-bytes", "1024",
                             "--cache-opaque-scan=on"}, err);
    REQUIRE_MESSAGE(bool(options), err);
    CHECK(options->gxm_headroom_bytes == 1024u);
    CHECK(options->cache_opaque_scan);
    CHECK_FALSE(parse_as_vita({"jsrf", "--xbe", "d.xbe", "--renderer", "gles2", "--gxm-display-queue", "4"}, err));
    CHECK(err == "--gxm-display-queue requires --renderer gxm");
}

TEST_CASE("M17-D17 (Vita build): --gxm-scope-windows takes frame ranges, needs --renderer gxm and reaches GpuOptions") {
    std::string err;
    auto options = parse_as_vita({"jsrf", "--xbe", "d.xbe", "--renderer", "gxm", "--gxm-scope-windows",
                                  "121-1111,1171-1441,1531-1621,1681-2941"}, err);
    REQUIRE_MESSAGE(bool(options), err);
    const std::vector<std::pair<uint64_t, uint64_t>> expected = {{121, 1111}, {1171, 1441}, {1531, 1621}, {1681, 2941}};
    CHECK(options->gxm_scope_windows == expected);
    rhi::GpuOptions gpu;
    host::apply_gxm_options(*options, gpu);
    CHECK(gpu.gxm_scope_windows == expected);
    // None by default.
    options = parse_as_vita({"jsrf", "--xbe", "d.xbe", "--renderer", "gxm"}, err);
    REQUIRE_MESSAGE(bool(options), err);
    CHECK(options->gxm_scope_windows.empty());
    // The --rhi-census-windows syntax: frame 1 or later, first no later than last, at most 64 ranges.
    for (const char* bad : {"0-10", "20-10", "10", "1-2,", "x-3"}) {
        CAPTURE(bad);
        CHECK_FALSE(parse_as_vita({"jsrf", "--xbe", "d.xbe", "--renderer", "gxm", "--gxm-scope-windows", bad}, err));
        CHECK(err == "--gxm-scope-windows needs comma-separated inclusive frame ranges from frame 1, such as "
                     "121-1111,1171-1441 (at most 64)");
    }
    CHECK_FALSE(parse_as_vita({"jsrf", "--xbe", "d.xbe", "--renderer", "gxm", "--gxm-scope-windows"}, err));
    CHECK_FALSE(parse_as_vita({"jsrf", "--xbe", "d.xbe", "--renderer", "gles2", "--gxm-scope-windows", "1-2"}, err));
    CHECK(err == "--gxm-scope-windows requires --renderer gxm");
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
    CHECK_FALSE(parse_as_vita({"jsrf", "--xbe", "d.xbe", "--renderer", "gxm", "--gxm-half-chains"}, err));
    CHECK(err == "--gxm-half-chains needs =on or =off");
    CHECK_FALSE(parse_as_vita({"jsrf", "--xbe", "d.xbe", "--renderer", "gxm", "--cache-opaque-scan"}, err));
    CHECK(err == "--cache-opaque-scan needs =on or =off");
}

TEST_CASE("M17-D22: the same command line on a PC build is refused through the parser's entry point") {
    std::vector<std::string> args{"jsrf", "--xbe", "d.xbe", "--renderer", "gxm"};
    std::vector<char*> argv;
    for (std::string& a : args) argv.push_back(a.data());
    std::string err;
    CHECK_FALSE(host::parse_cli_with_gxm(int(argv.size()), argv.data(), "C:/jsrf/bin", false, err));
    CHECK(err == "--renderer gxm is PS Vita only");
}

TEST_CASE("M18 (Vita build): --gxm-gpu-live takes a Razor metrics group 0-3, needs --renderer gxm and reaches GpuOptions") {
    std::string err;
    auto options = parse_as_vita({"jsrf", "--xbe", "d.xbe", "--renderer", "gxm"}, err);
    REQUIRE_MESSAGE(bool(options), err);
    CHECK(options->gxm_gpu_live == -1);   // off by default
    for (const int group : {0, 1, 2, 3}) {
        options = parse_as_vita({"jsrf", "--xbe", "d.xbe", "--renderer", "gxm", "--gxm-gpu-live",
                                 std::to_string(group).c_str(), "--gxm-scope-windows", "1171-1441"}, err);
        REQUIRE_MESSAGE(bool(options), err);
        CHECK(options->gxm_gpu_live == group);
        rhi::GpuOptions gpu;
        host::apply_gxm_options(*options, gpu);
        CHECK(gpu.gxm_gpu_live == group);
    }
    for (const char* bad : {"4", "-1", "x"}) {
        CHECK_FALSE(parse_as_vita({"jsrf", "--xbe", "d.xbe", "--renderer", "gxm", "--gxm-gpu-live", bad}, err));
        CHECK(err == "--gxm-gpu-live needs a Razor metrics group from 0 to 3");
    }
    CHECK_FALSE(parse_as_vita({"jsrf", "--xbe", "d.xbe", "--renderer", "gles2", "--gxm-gpu-live", "1"}, err));
    CHECK(err == "--gxm-gpu-live requires --renderer gxm");
    // Reported only over --gxm-scope-windows: without a window it would collect for nothing.
    CHECK_FALSE(parse_as_vita({"jsrf", "--xbe", "d.xbe", "--renderer", "gxm", "--gxm-gpu-live", "1"}, err));
    CHECK(err == "--gxm-gpu-live needs --gxm-scope-windows");
}

TEST_CASE("M18-D4.13 (Vita build): --gxm-resident-mirror=on|off, on by default, reaches GpuOptions") {
    std::string err;
    auto options = parse_as_vita({"jsrf", "--xbe", "d.xbe", "--renderer", "gxm"}, err);
    REQUIRE_MESSAGE(bool(options), err);
    CHECK(options->gxm_resident_mirror);
    rhi::GpuOptions gpu;
    host::apply_gxm_options(*options, gpu);
    CHECK(gpu.gxm_resident_mirror);
    options = parse_as_vita({"jsrf", "--xbe", "d.xbe", "--renderer", "gxm", "--gxm-resident-mirror=off"}, err);
    REQUIRE_MESSAGE(bool(options), err);
    CHECK_FALSE(options->gxm_resident_mirror);
    host::apply_gxm_options(*options, gpu);
    CHECK_FALSE(gpu.gxm_resident_mirror);
    CHECK_FALSE(parse_as_vita({"jsrf", "--xbe", "d.xbe", "--renderer", "gxm", "--gxm-resident-mirror"}, err));
    CHECK(err == "--gxm-resident-mirror needs =on or =off");
    CHECK_FALSE(parse_as_vita({"jsrf", "--xbe", "d.xbe", "--renderer", "gles2", "--gxm-resident-mirror=on"}, err));
    CHECK(err == "--gxm-resident-mirror requires --renderer gxm");
}

TEST_CASE("M22 (Vita build): --gxm-validate=on|off, off by default, reaches GpuOptions") {
    std::string err;
    auto options = parse_as_vita({"jsrf", "--xbe", "d.xbe", "--renderer", "gxm"}, err);
    REQUIRE_MESSAGE(bool(options), err);
    CHECK_FALSE(options->gxm_validate);
    rhi::GpuOptions gpu;
    host::apply_gxm_options(*options, gpu);
    CHECK_FALSE(gpu.gxm_validate);
    options = parse_as_vita({"jsrf", "--xbe", "d.xbe", "--renderer", "gxm", "--gxm-validate=on"}, err);
    REQUIRE_MESSAGE(bool(options), err);
    CHECK(options->gxm_validate);
    host::apply_gxm_options(*options, gpu);
    CHECK(gpu.gxm_validate);
    CHECK_FALSE(parse_as_vita({"jsrf", "--xbe", "d.xbe", "--renderer", "gxm", "--gxm-validate"}, err));
    CHECK(err == "--gxm-validate needs =on or =off");
    CHECK_FALSE(parse_as_vita({"jsrf", "--xbe", "d.xbe", "--renderer", "gles2", "--gxm-validate=on"}, err));
    CHECK(err == "--gxm-validate requires --renderer gxm");
}
