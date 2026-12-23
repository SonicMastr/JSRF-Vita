// jet2.cfg, in the format of the project's other Vita builds (host_common/cli's option file): one "--option value" a
// line, '#' comments, a UTF-8 byte order mark and CR line ends allowed.
#include <jet2_platform.h>

#include <stdio.h>
#include <stdlib.h>

#include "paths.h"

namespace jet2 {
namespace {

std::string trim(const std::string& text) {
    const size_t first = text.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) return std::string();
    return text.substr(first, text.find_last_not_of(" \t\r\n") - first + 1);
}

void add_option(const std::string& name, const std::string& value, Config& config) {
    if (name == "--data")
        config.data = value;
    else if (name == "--userdata")
        config.userdata = value;
    else if (name == "--cache")
        config.cache = value;
    else if (name == "--log")
        config.log = value;
    else if (name == "--env") {
        const size_t equals = value.find('=');
        if (equals != std::string::npos)
            config.environment.emplace_back(value.substr(0, equals), value.substr(equals + 1));
    } else {
        config.other.emplace_back(name, value);
    }
}

}  // namespace

bool read_config(const char* path, Config& config) {
    FILE* file = fopen(path, "rb");
    if (!file) return false;
    char line[1024];
    bool first = true;
    while (fgets(line, sizeof line, file)) {
        std::string text = line;
        if (first && text.compare(0, 3, "\xef\xbb\xbf") == 0) text.erase(0, 3);
        first = false;
        text = trim(text);
        if (text.empty() || text[0] == '#') continue;
        const size_t space = text.find_first_of(" \t");
        const std::string name = text.substr(0, space);
        add_option(name, space == std::string::npos ? std::string() : trim(text.substr(space)), config);
    }
    fclose(file);
    return true;
}

void apply_config(const Config& config) {
    Roots folders;
    folders.base = native_path(config.base);
    folders.data = config.data.empty() ? folders.base + "/game" : native_path(config.data);
    folders.userdata = config.userdata.empty() ? folders.base + "/save" : native_path(config.userdata);
    // The cache is on the card whatever the save folder is: the saves may be on the PC (host0:), and every file the
    // game looks for in its cache would then be asked of the PC.
    folders.cache = !config.cache.empty() ? native_path(config.cache) : folders.base + "/cache";
    set_roots(folders);
    if (!config.data.empty()) setenv("JSRF_DATA", folders.data.c_str(), 1);
    if (!config.userdata.empty()) setenv("JSRF_SAVE", folders.userdata.c_str(), 1);
    setenv("JSRF_CACHE", folders.cache.c_str(), 1);   // the port's edit of host/files.cpp
    for (const auto& variable : config.environment) setenv(variable.first.c_str(), variable.second.c_str(), 1);
}

}  // namespace jet2
