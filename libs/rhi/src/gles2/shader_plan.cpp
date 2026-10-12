#include "gles2/shader_plan.h"
#include "gles2/program_cache.h"
#include <utility>
namespace rhi::gles2 {
void ShaderPlanIndex::observe(size_t slot, bool attempted, const std::string& key) {
    if (slot >= slots_.size()) return;
    auto& entry = slots_[slot];
    entry.occupied = true;
    (attempted ? entry.attempted : entry.pending) = key;
}
void ShaderPlanIndex::claim(size_t slot) {
    if (slot >= slots_.size()) return;
    auto& entry = slots_[slot];
    entry.attempted = std::move(entry.pending);
    entry.pending.clear();
}
size_t ShaderPlanIndex::first_empty() const {
    for (size_t slot = 0; slot < slots_.size(); ++slot) if (!slots_[slot].occupied) return slot;
    return slots_.size();
}
ShaderPlanStatus ShaderPlanIndex::status(const std::string& key,
    const std::function<bool(size_t,bool)>& verify) const {
    if (key.empty()) return ShaderPlanStatus::Missing;
    for (size_t slot = 0; slot < slots_.size(); ++slot) {
        const auto& entry = slots_[slot];
        if (entry.pending == key && verify(slot, false)) return ShaderPlanStatus::Pending;
        if (entry.attempted == key && verify(slot, true)) return ShaderPlanStatus::Attempted;
    }
    return ShaderPlanStatus::Missing;
}
namespace {
constexpr char kRecordIdentity[] = "JSRF deferred shader plan v1";
bool valid(const ShaderPlan& plan) {
    // NV2A inputs retain eight locations. The fixed point fallback has one
    // additional PSIZE binding, guarded by the driver's attribute limit.
    if (plan.attributes.size() > 9 ||
        (plan.attributes.size() == 9 && (plan.strict_vertex || plan.attributes.back() != "in_point_size")) ||
        plan.vertex.empty() || plan.fragment.empty() ||
        plan.vertex.size() > kMaxProgramIdentityBytes || plan.fragment.size() > kMaxProgramIdentityBytes ||
        plan.vertex.find('\0') != std::string::npos || plan.fragment.find('\0') != std::string::npos) return false;
    size_t size = plan.vertex.size() + plan.fragment.size() + 256;
    for (const auto& name : plan.attributes) {
        if (name.empty() || name.size() > 64) return false;
        for (size_t i = 0; i < name.size(); ++i) {
            const char c = name[i];
            if (!(c == '_' || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                  (i && c >= '0' && c <= '9'))) return false;
        }
        size += name.size() + 16;
    }
    return size <= kMaxProgramIdentityBytes;
}
void word(std::vector<uint8_t>& out, uint32_t value) {
    // Explicit little endian framing, shared by ARM and desktop tests (M16-D3).
    for (unsigned i = 0; i < 4; ++i) out.push_back(uint8_t(value >> (i * 8)));
}
void string(std::vector<uint8_t>& out, const std::string& value) {
    word(out, uint32_t(value.size())); out.insert(out.end(), value.begin(), value.end());
}
class Reader {
public:
    explicit Reader(const std::vector<uint8_t>& bytes) : bytes_(bytes) {}
    bool word(uint32_t& value) {
        if (bytes_.size() - offset_ < 4) return false;
        value = 0;
        for (unsigned i = 0; i < 4; ++i) value |= uint32_t(bytes_[offset_++]) << (i * 8);
        return true;
    }
    bool string(std::string& value) {
        uint32_t length;
        if (!word(length) || length > bytes_.size() - offset_) return false;
        value.assign(reinterpret_cast<const char*>(bytes_.data() + offset_), length);
        offset_ += length; return true;
    }
    bool done() const { return offset_ == bytes_.size(); }
private:
    const std::vector<uint8_t>& bytes_;
    size_t offset_ = 0;
};
}
std::string shader_plan_identity(const ShaderPlan& plan) {
    if (!valid(plan)) return {};
    // Preserve the existing binary-cache identity, including compiler profile
    // and ordered bindings. Source lengths prevent ambiguous concatenation.
    std::string identity = "JSRF GLES2 program v2 pair semantics\nbindings\n";
    if (plan.strict_vertex) identity += "strict NV2A vertex fastmath=0 fastprecision=0\n";
    for (size_t i = 0; i < plan.attributes.size(); ++i)
        identity += std::to_string(i) + " " + plan.attributes[i] + "\n";
    identity += "vertex " + std::to_string(plan.vertex.size()) + "\n" + plan.vertex;
    identity += "fragment " + std::to_string(plan.fragment.size()) + "\n" + plan.fragment;
    return identity;
}
std::vector<uint8_t> encode_shader_plan(const std::string& driver, const ShaderPlan& plan) {
    if (!valid(plan)) return {};
    std::vector<uint8_t> bytes;
    word(bytes, plan.strict_vertex ? 1 : 0); word(bytes, uint32_t(plan.attributes.size()));
    for (const auto& name : plan.attributes) string(bytes, name);
    string(bytes, plan.vertex); string(bytes, plan.fragment);
    return encode_program_cache(driver, kRecordIdentity, bytes);
}
bool decode_shader_plan(const std::vector<uint8_t>& record, const std::string& driver, ShaderPlan& out) {
    std::vector<uint8_t> bytes;
    if (record.size() > kMaxProgramIdentityBytes + 2048 ||
        !decode_program_cache(record, driver, kRecordIdentity, bytes) || bytes.size() > kMaxProgramIdentityBytes)
        return false;
    ShaderPlan plan;
    Reader reader(bytes);
    uint32_t strict, count;
    if (!reader.word(strict) || strict > 1 || !reader.word(count) || count > 9) return false;
    plan.strict_vertex = strict != 0;
    plan.attributes.resize(count);
    for (auto& name : plan.attributes) if (!reader.string(name)) return false;
    if (!reader.string(plan.vertex) || !reader.string(plan.fragment) || !reader.done() || !valid(plan)) return false;
    out = std::move(plan); return true;
}
}
