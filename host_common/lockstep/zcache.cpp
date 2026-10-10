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

bool zcache_warm(const std::filesystem::path& userdata, std::string* io_error) {
    namespace fs = std::filesystem;
    const fs::path cache = userdata / "cache";
    std::error_code ec;
    const auto fail = [&](const std::string& why) {
        if (io_error) *io_error = why;
        return false;   // an unreadable cache is a cold one
    };
    const fs::file_status status = fs::status(cache, ec);
    if (status.type() == fs::file_type::not_found) return false;   // no cache folder yet: cold, not an error
    if (ec) return fail(ec.message());
    if (status.type() != fs::file_type::directory) return fail(cache.string() + " is not a folder");
    bool marker_found = false;
    const std::string marker = lower(kWarmCacheMarker);
    // An explicit loop with increment(ec): the range-for's operator++ would throw on a read error, and boot() must not.
    fs::recursive_directory_iterator it(cache, ec);
    if (ec) return fail(ec.message());
    for (; it != fs::recursive_directory_iterator(); it.increment(ec)) {
        if (ec) return fail(ec.message());
        const fs::directory_entry& e = *it;
        if (!e.is_regular_file(ec)) {
            if (ec) return fail(ec.message());
            continue;
        }
        const std::string name = e.path().filename().string();
        if (!name.empty() && name.back() == '~') return false;   // a copy in progress
        // Iterator entries are built beneath cache; only their relative names
        // matter. Canonicalization needlessly calls Vita's unsupported realpath.
        const fs::path relative = e.path().lexically_relative(cache); // <n>/Media/Cache/JSRF_CACHE_COMPLETE.CMP
        const std::string text = lower(relative.generic_string());
        const size_t slash = text.find('/');
        const std::string partition = slash == std::string::npos ? "" : text.substr(0, slash);
        if ((partition == "3" || partition == "4" || partition == "5") && text.substr(slash + 1) == marker)
            marker_found = true;
    }
    if (ec) return fail(ec.message());
    return marker_found;
}

}  // namespace host::lockstep
