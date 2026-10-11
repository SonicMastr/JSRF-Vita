#pragma once
#include <string>
#include <vector>
#include <cstdint>

namespace rhi::gles2 {
// M16-D3: a bounded, owned compile request. Only Vita userdata persists
// generated sources; no guest memory or GL object survives this record.
struct ShaderPlan {
    std::string vertex, fragment;
    std::vector<std::string> attributes;
    bool strict_vertex = false;
};
constexpr size_t kMaxDeferredShaderPlans = 32;
std::string shader_plan_identity(const ShaderPlan& plan);
std::vector<uint8_t> encode_shader_plan(const std::string& driver, const ShaderPlan& plan);
// Driver identity and checksum are checked before decoding. Failure leaves out untouched.
bool decode_shader_plan(const std::vector<uint8_t>& record, const std::string& driver, ShaderPlan& out);
} // namespace rhi::gles2
