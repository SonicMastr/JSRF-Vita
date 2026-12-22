// A temporary folder for the file tests, set up as the port's folders (jet2::Config).
#pragma once

#include <jet2_platform.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>

#include <string>

namespace test_support {

struct TempTree {
    std::string root;

    TempTree() {
        char pattern[] = "/tmp/jet2-platform-XXXXXX";
        root = mkdtemp(pattern);
        make("game");
        make("save");
        make("cache");
        jet2::Config config;
        config.base = root;
        jet2::apply_config(config);
    }

    // Removes only what mkdtemp made for this object.
    ~TempTree() {
        const std::string command = "rm -rf -- '" + root + "'";
        if (root.rfind("/tmp/jet2-platform-", 0) == 0) (void)!system(command.c_str());
    }

    std::string path(const std::string& relative) const { return root + "/" + relative; }
    void make(const std::string& relative) const { mkdir(path(relative).c_str(), 0755); }

    void write(const std::string& relative, const std::string& text) const {
        FILE* file = fopen(path(relative).c_str(), "wb");
        fwrite(text.data(), 1, text.size(), file);
        fclose(file);
    }

    std::string read(const std::string& relative) const {
        std::string text;
        if (FILE* file = fopen(path(relative).c_str(), "rb")) {
            char buffer[4096];
            size_t got;
            while ((got = fread(buffer, 1, sizeof buffer, file)) > 0) text.append(buffer, got);
            fclose(file);
        }
        return text;
    }
};

inline std::wstring widen(const std::string& text) { return std::wstring(text.begin(), text.end()); }

}  // namespace test_support
