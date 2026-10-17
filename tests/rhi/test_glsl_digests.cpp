// The GLSL guard of spec M17-D9 (plan Task 1): the GLSL ES every shared emitter writes must stay byte-identical while
// the Cg dialects change, because it is the production GLES2 path and the identity of the Vita's O3 shader seed.
// The inputs are synthetic (tests/support/glsl_digest_inputs.h).
#include <doctest/doctest.h>

#include <cinttypes>
#include <cstdio>
#include <set>
#include <string>

#include "glsl_digest_inputs.h"

namespace {
std::string hex64(uint64_t value) {
    char text[32];
    std::snprintf(text, sizeof text, "0x%016" PRIx64 "ull", value);
    return text;
}
}  // namespace

TEST_CASE("fnv1a64 matches the published FNV-1a 64 test vectors") {
    CHECK(test_support::fnv1a64("") == 0xcbf29ce484222325ull);
    CHECK(test_support::fnv1a64("a") == 0xaf63dc4c8601ec8cull);
    CHECK(test_support::fnv1a64("foobar") == 0x85944171f73967e8ull);
}

TEST_CASE("GLSL emitted by every emitter is pinned (spec M17-D9)") {
    const auto cases = test_support::glsl_digest_cases(JSRF_SOURCE_DIR "/libs/rhi/src/gles2/shaders");
    REQUIRE(cases.size() > 100);   // the table covers every emitter; a smaller list means an input stopped building
    std::set<std::string> names;
    for (const auto& test_case : cases) {
        CAPTURE(test_case.name);
        // Names are the table's keys.
        CHECK_MESSAGE(names.insert(test_case.name).second, "duplicate case name");
        // An emitter that refuses a synthetic input would hide its template from the guard.
        if (test_case.source.empty()) {
            FAIL_CHECK("the emitter refused the input: " << test_case.refusal);
            continue;
        }
        const uint64_t actual = test_support::fnv1a64(test_case.source);
        const auto expected = test_support::kGlslDigests.find(test_case.name);
        if (expected == test_support::kGlslDigests.end()) {
            // Prints the table row, so that a baseline can be copied from the output.
            FAIL_CHECK("no pinned digest; baseline row:  {\"" << test_case.name << "\", " << hex64(actual) << "},");
        } else {
            CHECK_MESSAGE(expected->second == actual, "GLSL changed; actual row:  {\"" << test_case.name << "\", "
                                                       << hex64(actual) << "},");
        }
    }
    // A pinned name no input produces any more is a guard that stopped guarding.
    for (const auto& row : test_support::kGlslDigests)
        CHECK_MESSAGE(names.count(row.first) == 1, "pinned digest without an input: ", row.first);
}
