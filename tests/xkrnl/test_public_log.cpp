// xkrnl/log.h: the log functions the replacement libraries use (spec M3a §4.1).
#include <doctest/doctest.h>
#include <xkrnl/log.h>

#include "kernel_fixture.h"

TEST_CASE("xkrnl::log writes one formatted line through the host hook") {
    g_log.clear();
    KernelFixture f(xkrnl::HostHooks{nullptr, &capture_log});
    xkrnl::log(xkrnl::LogLevel::Info, "d3d: CreateDevice %dx%d", 640, 480);
    CHECK(count_log_lines_starting_with("d3d: CreateDevice 640x480") == 1);
}

TEST_CASE("xkrnl::warn_once logs once per function and value") {
    g_log.clear();
    KernelFixture f(xkrnl::HostHooks{nullptr, &capture_log});
    xkrnl::warn_once("D3DDevice_CreateTexture", 0x1234, "format not supported");
    xkrnl::warn_once("D3DDevice_CreateTexture", 0x1234, "format not supported");
    xkrnl::warn_once("D3DDevice_CreateTexture", 0x5678, "format not supported");
    CHECK(count_log_lines_starting_with("D3DDevice_CreateTexture") == 2);
}

TEST_CASE("xkrnl::log without a current kernel drops the line instead of crashing") {
    xkrnl::log(xkrnl::LogLevel::Info, "nobody listens");   // no KernelFixture: no kernel is current
    CHECK(true);   // reaching here is the check: the call must not abort
}
