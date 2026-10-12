#include <doctest/doctest.h>
#include "gles2/shader_plan.h"
#include "gles2/program_cache.h"
using namespace rhi::gles2;
TEST_CASE("shader warmup index: new fingerprints perform no old-record reads and collisions verify exact identity") {
    ShaderPlanIndex index;
    index.observe(0, false, "collision");
    index.observe(1, true, "collision");
    index.observe(2, true, ""); // Malformed file still occupies its slot.
    CHECK(index.first_empty() == 3);
    unsigned reads = 0;
    const auto verify = [&](size_t slot, bool attempted) {
        ++reads;
        return slot == 1 && attempted;
    };
    CHECK(index.status("new", verify) == ShaderPlanStatus::Missing);
    CHECK(reads == 0);
    CHECK(index.status("collision", verify) == ShaderPlanStatus::Attempted);
    CHECK(reads == 2); // First candidate collides but fails full verification.
    for (size_t slot = 3; slot < kMaxDeferredShaderPlans; ++slot) index.observe(slot, false, "key");
    CHECK(index.first_empty() == kMaxDeferredShaderPlans);
    index.claim(0);
    CHECK(index.status("collision", [](size_t slot, bool attempted) { return slot == 0 && attempted; }) == ShaderPlanStatus::Attempted);
    CHECK(index.first_empty() == kMaxDeferredShaderPlans); // Failed attempts retain occupancy.
}
TEST_CASE("shader warmup plans: exact pair and bindings survive bounded driver-specific records") {
    ShaderPlan plan{"#version 100\nvertex\n", "#version 100\nfragment\n", {"in_v0", "in_v15"}, true};
    const auto bytes = encode_shader_plan("driver A", plan);
    REQUIRE_FALSE(bytes.empty());
    ShaderPlan decoded;
    REQUIRE(decode_shader_plan(bytes, "driver A", decoded));
    CHECK(decoded.vertex == plan.vertex); CHECK(decoded.fragment == plan.fragment);
    CHECK(decoded.attributes == plan.attributes); CHECK(decoded.strict_vertex);
    CHECK(shader_plan_identity(decoded) == shader_plan_identity(plan));
    const auto original = shader_plan_identity(plan);
    plan.attributes[1] = "in_v3"; CHECK(shader_plan_identity(plan) != original);
    plan.attributes[1] = "in_v15"; plan.strict_vertex = false;
    CHECK(shader_plan_identity(plan) != original);
    decoded.vertex = "untouched";
    CHECK_FALSE(decode_shader_plan(bytes, "driver B", decoded));
    CHECK(decoded.vertex == "untouched");
    auto corrupt = bytes; corrupt.back() ^= 1;
    CHECK_FALSE(decode_shader_plan(corrupt, "driver A", decoded));
    for (size_t n = 0; n < bytes.size(); ++n) {
        corrupt.assign(bytes.begin(), bytes.begin() + n);
        CHECK_FALSE(decode_shader_plan(corrupt, "driver A", decoded));
    }
    corrupt = bytes; corrupt.push_back(0);
    CHECK_FALSE(decode_shader_plan(corrupt, "driver A", decoded));
    CHECK(decoded.vertex == "untouched");
}
TEST_CASE("shader warmup plans: reject excessive or invalid input before persistence") {
    ShaderPlan plan{"v", "f", {"in_v0"}, true};
    plan.attributes.resize(9, "valid");
    CHECK(encode_shader_plan("driver", plan).empty());
    plan.attributes = {"invalid\nname"};
    CHECK(encode_shader_plan("driver", plan).empty());
    plan.attributes = {"valid"}; plan.vertex.assign(kMaxProgramIdentityBytes, 'v');
    CHECK(encode_shader_plan("driver", plan).empty());
    plan.vertex = std::string("v\0bad", 5);
    CHECK(encode_shader_plan("driver", plan).empty());
}

TEST_CASE("shader warmup plans: ninth point binding survives framing without enlarging NV2A inputs") {
    ShaderPlan plan{"v", "f", {"in_position", "in_normal", "in_diffuse", "in_specular",
        "in_uv0", "in_uv1", "in_uv2", "in_uv3", "in_point_size"}, false};
    const auto bytes = encode_shader_plan("driver",plan);
    REQUIRE_FALSE(bytes.empty());
    ShaderPlan decoded;
    REQUIRE(decode_shader_plan(bytes,"driver",decoded));
    CHECK(decoded.attributes == plan.attributes);
    plan.strict_vertex = true;
    CHECK(encode_shader_plan("driver",plan).empty());
    plan.strict_vertex = false; plan.attributes.push_back("in_extra");
    CHECK(encode_shader_plan("driver",plan).empty());
}
TEST_CASE("shader warmup plans: reject checksummed malformed payloads without changing output") {
    ShaderPlan decoded; decoded.vertex = "untouched";
    const auto reject = [&decoded](const std::vector<uint8_t>& payload) {
        const auto bytes = encode_program_cache("driver", "JSRF deferred shader plan v1", payload);
        REQUIRE_FALSE(bytes.empty());
        CHECK_FALSE(decode_shader_plan(bytes, "driver", decoded));
        CHECK(decoded.vertex == "untouched");
    };
    reject({2,0,0,0,0,0,0,0}); // unknown compiler profile
    reject({1,0,0,0,9,0,0,0}); // too many bindings
    reject({1,0,0,0,1,0,0,0,255,255,255,255}); // length cannot escape the payload
    reject({1,0,0,0,0,0,0,0,1,0,0,0,'v',1,0,0,0,'f',0}); // trailing byte
}
