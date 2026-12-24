// A file that stays usable through a suspend of the console, which closes it behind our back (os_files.h, file_gone):
// a call that fails for that reason opens the file again and is made once more. Any thread may use it at any time.
#pragma once

#include <atomic>
#include <string>
#include <vector>

#include "os.h"
#include "os_files.h"

namespace jet2 {

class OpenFile {
public:
    // Takes over a descriptor that file_open(path, flags) gave.
    OpenFile(int descriptor, std::string path, unsigned flags);
    ~OpenFile() { close(); }
    // No other thread may be in a call on it.
    void close();
    OpenFile(const OpenFile&) = delete;
    OpenFile& operator=(const OpenFile&) = delete;

    // As the calls of os_files.h.
    long long read(void* out, size_t bytes, uint64_t offset);
    long long write(const void* in, size_t bytes, uint64_t offset);
    bool info(os::FileInfo& info);
    bool truncate(uint64_t bytes);
    bool sync();

private:
    // Whether a call on `used` that failed should be made again: the system had closed it, and the file is open again.
    bool opened_again(int used);

    const std::string path_;
    const unsigned flags_;
    std::atomic<int> descriptor_;
    // What the system closed. They are given back at the end only: another thread may be about to use one still, and
    // its number must not belong to another file by then.
    std::vector<int> closed_;
};

}  // namespace jet2
