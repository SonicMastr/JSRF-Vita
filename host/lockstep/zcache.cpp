#include "lockstep/zcache.h"

#include <algorithm>
#include <cctype>
#include <string>
#include <system_error>

namespace host::lockstep {
namespace {

std::string lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return char(std::tolower(c)); });
    return s;
}

}  // namespace

bool zcache_warm(const std::filesystem::path& userdata) {
    namespace fs = std::filesystem;
    const fs::path cache = userdata / "cache";
    std::error_code ec;
    if (!fs::is_directory(cache, ec)) return false;
    bool marker_found = false;
    const std::string marker = lower(kWarmCacheMarker);
    for (const fs::directory_entry& e : fs::recursive_directory_iterator(cache, ec)) {
        if (!e.is_regular_file(ec)) continue;
        const std::string name = e.path().filename().string();
        if (!name.empty() && name.back() == '~') return false;   // a copy in progress
        const fs::path relative = fs::relative(e.path(), cache, ec);   // <n>/Media/Cache/JSRF_CACHE_COMPLETE.CMP
        const std::string text = lower(relative.generic_string());
        const size_t slash = text.find('/');
        const std::string partition = slash == std::string::npos ? "" : text.substr(0, slash);
        if ((partition == "3" || partition == "4" || partition == "5") && text.substr(slash + 1) == marker)
            marker_found = true;
    }
    return marker_found;
}

}  // namespace host::lockstep
