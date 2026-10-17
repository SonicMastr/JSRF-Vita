#include <doctest/doctest.h>
#include "../support/psp2cgc.h"

// The compile-check helper the M17 Cg emitter tests share (tests/support/psp2cgc.h). Skips without JSRF_PSP2CGC.

TEST_CASE("psp2cgc helper compiles a valid fragment program and reports a broken one") {
    const auto valid = test_support::compile_cg(
        "float4 main(float4 colour : COLOR0) : COLOR { return colour; }\n", "sce_fp_psp2", {"-O3"});
    if (!valid.ran) {
        MESSAGE("JSRF_PSP2CGC is not set: psp2cgc compile checks skipped");
        return;
    }
    CHECK_MESSAGE(valid.ok, valid.output);
    const auto broken = test_support::compile_cg("float4 main() : COLOR { return undeclared; }\n", "sce_fp_psp2");
    CHECK(broken.ran);
    CHECK_FALSE(broken.ok);
    CHECK(broken.output.find("undeclared") != std::string::npos);
}
