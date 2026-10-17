#include "miss_policy.h"

namespace rhi::gxm::m17 {

namespace {

std::string hex_text(const char* kind, const std::vector<uint8_t>& bytes) {
    static const char digits[] = "0123456789abcdef";
    std::string text = kind;
    text += ' ';
    for (const uint8_t byte : bytes) {
        text += digits[byte >> 4];
        text += digits[byte & 15];
    }
    return text;
}

bool is_bounded(const VertexProgramKey& key) {
    return key.family == Family::Nv2aVertex && key.lowering == Lowering::Bounded;
}

}  // namespace

bool MissLog::append(const std::string& key_text) {
    if (!known_.insert(key_text).second) return false;
    pending_.push_back(key_text);
    return true;
}

std::string key_text(const VertexProgramKey& key) { return hex_text("vertex", encode_key(key)); }
std::string key_text(const FragmentProgramKey& key) { return hex_text("fragment", encode_key(key)); }

Resolved resolve_draw(const DrawKeys& keys, const BankView& bank, bool strict_or_deterministic, MissLog& log) {
    Resolved result;
    bool any_miss = false;

    // The vertex program. A bounded program's miss falls back to the strict one (M17-D11); a miss of the strict
    // program too is logged, since the bank build needs both.
    bool vertex_usable = bank.find(keys.vertex) != nullptr;
    if (!vertex_usable) {
        any_miss = true;
        log.append(key_text(keys.vertex));
        if (is_bounded(keys.vertex) && keys.strict_fallback) {
            if (bank.find(*keys.strict_fallback) != nullptr) {
                vertex_usable = true;
                result.strict_vertex = true;
            } else {
                log.append(key_text(*keys.strict_fallback));
            }
        }
    }

    const bool fragment_usable = bank.find(keys.fragment) != nullptr;
    if (!fragment_usable) {
        any_miss = true;
        log.append(key_text(keys.fragment));
    }

    if (!any_miss) {
        result.resolution = Resolution::Exact;
    } else if (strict_or_deterministic || !vertex_usable) {
        result.resolution = Resolution::Fail;
        result.strict_vertex = false;
    } else if (!fragment_usable) {
        result.resolution = Resolution::Magenta;
    } else {
        result.resolution = Resolution::StrictFallback;
    }
    return result;
}

void count_resolution(BackendStats& stats, Resolution resolution) {
    switch (resolution) {
        case Resolution::Exact: break;
        case Resolution::StrictFallback: ++stats.bank_misses; ++stats.strict_fallbacks; break;
        case Resolution::Magenta: ++stats.bank_misses; ++stats.magenta_draws; break;
        case Resolution::Fail: ++stats.bank_misses; break;
    }
}

}  // namespace rhi::gxm::m17
