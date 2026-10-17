#pragma once
#include "gles2/program_cache.h"

namespace rhi::gles2 {
// A bounded host0 root has no traversal, quoting or empty path components.
inline bool safe_host0_seed_directory(const std::string& directory) {
    if (directory.size() <= 6 || directory.size() > 128 || directory.compare(0, 6, "host0:")) return false;
    bool component = false;
    for (size_t i = 6; i < directory.size(); ++i) {
        const char c = directory[i];
        if (c == '/') {
            if (!component) return false;
            component = false;
        } else {
            if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                  (c >= '0' && c <= '9') || c == '_' || c == '-')) return false;
            component = true;
        }
    }
    return component;
}

template<class Read>
bool read_cache_with_host0_seed(const std::string& primary, const std::string& key,
                               const std::string& directory, Read read,
                               std::vector<uint8_t>& record, std::string& selected) {
    // A readable ux0 record owns the result, including any later rejection.
    // Only bounded read failure may try a seed; validation/import remain at the caller.
    selected = primary;
    if (read(primary, record, kMaxProgramCacheBytes)) return true;
    if (!safe_host0_seed_directory(directory) || key.size() != 16) return false;
    for (char c : key)
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return false;
    selected = directory + "/" + key + ".bin";
    return read(selected, record, kMaxProgramCacheBytes);
}
}
