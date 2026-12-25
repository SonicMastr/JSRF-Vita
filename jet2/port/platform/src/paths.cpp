// Path mapping. A name goes to the system as it is written: the Vita's file systems take it whatever its case (1st_read
// guide, app0: "UTF-8, case-insensitive"; SDK Tools guide, file serving: insensitive by default).
#include "paths.h"

#include <ctype.h>

#include <vector>

#include "os.h"

namespace jet2 {
namespace {

struct State {
    os::Mutex* mutex = os::mutex_create();
    Roots roots{"ux0:data/jsrf", "ux0:data/jsrf/game", "ux0:data/jsrf/save", "ux0:data/jsrf/cache"};
};

State& state() {
    static State* s = new State;
    return *s;
}

struct Locked {
    Locked() { os::mutex_lock(state().mutex); }
    ~Locked() { os::mutex_unlock(state().mutex); }
};

// "ux0:", "host0:": two or more characters and a colon before any slash.
size_t device_length(const std::string& path) {
    const size_t colon = path.find(':');
    if (colon == std::string::npos || colon < 2 || path.find('/') < colon) return 0;
    return colon + 1;
}

// The root a path starts from, which its parts are joined to, and where the rest of it begins.
std::string root_of(const std::string& path, size_t* rest) {
    *rest = 0;
    if (path.size() >= 2 && isalpha((unsigned char)path[0]) && path[1] == ':' && (path.size() == 2 || path[2] == '/')) {
        *rest = 2;
        const Roots current = roots();
        switch (toupper((unsigned char)path[0])) {
            case 'D': return current.data;
            case 'T':
            case 'U': return current.userdata;
            case 'Z': return current.cache;
            default: return path.substr(0, 2);
        }
    }
    if (const size_t device = device_length(path)) {
        *rest = device;
        return path.substr(0, device);
    }
    if (!path.empty() && path[0] == '/') {
        *rest = 1;
        return "/";
    }
    return roots().base;
}

std::vector<std::string> split(const std::string& path, size_t from) {
    std::vector<std::string> parts;
    size_t at = from;
    while (at < path.size()) {
        size_t end = path.find('/', at);
        if (end == std::string::npos) end = path.size();
        const std::string part = path.substr(at, end - at);
        if (part == "..") {
            if (!parts.empty()) parts.pop_back();
        } else if (!part.empty() && part != ".") {
            parts.push_back(part);
        }
        at = end + 1;
    }
    return parts;
}

std::string join(const std::string& folder, const std::string& name) {
    // A device root ("host0:") takes its first name without a slash; "host0:C:" is a folder of it.
    const bool device_root = !folder.empty() && device_length(folder) == folder.size();
    if (folder.empty() || device_root || folder.back() == '/') return folder + name;
    return folder + "/" + name;
}

}  // namespace

void set_roots(const Roots& roots) {
    Locked locked;
    state().roots = roots;
}

Roots roots() {
    Locked locked;
    return state().roots;
}

std::string native_path(const std::string& path) {
    std::string text = path;
    for (char& c : text)
        if (c == '\\') c = '/';
    size_t rest = 0;
    std::string result = root_of(text, &rest);
    while (result.size() > 1 && result.back() == '/') result.pop_back();
    for (const std::string& part : split(text, rest)) result = join(result, part);
    return result;
}

}  // namespace jet2
