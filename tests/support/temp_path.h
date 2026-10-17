// A private temporary directory for a test (header-only, C++17, no platform calls beyond the process id).
//
// Tests used to write to fixed names under the system temporary directory (`temp_directory_path() / "jsrf_x"`), so two
// test processes running at once (two presets, two worktrees) collided and failed at random. TempDir claims a fresh
// directory instead:
//
//     test_support::TempDir dir("symdb");
//     write(dir.path() / "file.csv");
//
// The name is "jsrf_<label>_<process id>_<counter>". The process id keeps two processes apart and the counter keeps two
// TempDirs of one process apart. The claim itself is std::filesystem::create_directory, which reports whether it made
// the directory: a name that already exists (left by a crashed run whose process id was reused, say) is skipped, so a
// directory is never shared. The directory and everything in it is removed when the object is destroyed.
//
// A path a test expects NOT to exist is `dir.path() / "no_such_dir"`, which is never created.
#pragma once

#include <atomic>
#include <filesystem>
#include <stdexcept>
#include <string>
#include <system_error>

#if defined(_WIN32)
#include <process.h>   // _getpid
#else
#include <unistd.h>    // getpid
#endif

namespace test_support {

class TempDir {
public:
    explicit TempDir(const std::string& label) {
        static std::atomic<unsigned> counter{0};
        const std::filesystem::path root = std::filesystem::temp_directory_path();
        // Far more tries than any run needs; a limit only so a read-only temporary directory fails instead of looping.
        for (int attempt = 0; attempt < 100000; ++attempt) {
            const std::filesystem::path candidate =
                root / ("jsrf_" + label + "_" + std::to_string(process_id()) + "_" + std::to_string(counter++));
            std::error_code error;
            if (std::filesystem::create_directory(candidate, error)) {
                path_ = candidate;
                return;
            }
            if (error) throw std::runtime_error("TempDir: cannot create " + candidate.string() + ": " + error.message());
            // create_directory returned false without an error: the name exists. Try the next one.
        }
        throw std::runtime_error("TempDir: no free directory name for \"" + label + "\"");
    }

    ~TempDir() {
        std::error_code ignore;
        std::filesystem::remove_all(path_, ignore);
    }

    TempDir(const TempDir&) = delete;
    TempDir& operator=(const TempDir&) = delete;

    const std::filesystem::path& path() const { return path_; }

private:
    static long process_id() {
#if defined(_WIN32)
        return static_cast<long>(_getpid());
#else
        return static_cast<long>(getpid());
#endif
    }

    std::filesystem::path path_;
};

}  // namespace test_support
