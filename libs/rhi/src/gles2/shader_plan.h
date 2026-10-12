#pragma once
#include <string>
#include <vector>
#include <cstdint>
#include <array>
#include <functional>

namespace rhi::gles2 {
// M16-D3: a bounded, owned compile request. Only Vita userdata persists
// generated sources; no guest memory or GL object survives this record.
struct ShaderPlan {
    std::string vertex, fragment;
    std::vector<std::string> attributes;
    bool strict_vertex = false;
};
constexpr size_t kMaxDeferredShaderPlans = 32;
enum class ShaderPlanStatus { Missing, Pending, Attempted };
// Startup indexes occupied files and their short cache fingerprints. A
// matching fingerprint only permits a full framed-record identity check;
// collisions cannot authorize reuse. No shader source is retained here.
class ShaderPlanIndex {
public:
    void observe(size_t slot, bool attempted, const std::string& key);
    void claim(size_t slot);
    size_t first_empty() const;
    ShaderPlanStatus status(const std::string& key, const std::function<bool(size_t,bool)>& verify) const;
private:
    struct Slot { bool occupied = false; std::string pending, attempted; };
    std::array<Slot, kMaxDeferredShaderPlans> slots_;
};
std::string shader_plan_identity(const ShaderPlan& plan);
std::vector<uint8_t> encode_shader_plan(const std::string& driver, const ShaderPlan& plan);
// Driver identity and checksum are checked before decoding. Failure leaves out untouched.
bool decode_shader_plan(const std::vector<uint8_t>& record, const std::string& driver, ShaderPlan& out);
} // namespace rhi::gles2
