#include "open_file.h"

#include <jet2_platform.h>

namespace jet2 {
namespace {

// Held while a file is opened again: one for all files, as that is rare. Guards closed_ too.
os::Mutex* reopen_mutex() {
    static os::Mutex* mutex = os::mutex_create();
    return mutex;
}

}  // namespace

OpenFile::OpenFile(int descriptor, std::string path, unsigned flags)
    : path_(std::move(path)),
      // Opened again, the file keeps what it has.
      flags_(flags & (os::kFileRead | os::kFileWrite)),
      descriptor_(descriptor) {}

void OpenFile::close() {
    for (const int closed : closed_) os::file_close(closed);
    closed_.clear();
    if (descriptor_ >= 0) os::file_close(descriptor_);
    descriptor_ = -1;
}

bool OpenFile::opened_again(int used) {
    if (!os::file_gone(used)) return false;
    os::mutex_lock(reopen_mutex());
    bool open = descriptor_ != used;  // another thread has done it
    if (!open) {
        os::FileError error = os::FileError::None;
        const int descriptor = os::file_open(path_.c_str(), flags_, &error);
        open = descriptor >= 0;
        if (open) {
            closed_.push_back(used);
            descriptor_ = descriptor;
        }
        log_line(open ? "%s: closed by a suspend, open again" : "%s: closed by a suspend, and cannot be opened again",
                 path_.c_str());
    }
    os::mutex_unlock(reopen_mutex());
    return open;
}

long long OpenFile::read(void* out, size_t bytes, uint64_t offset) {
    for (;;) {
        const int file = descriptor_;
        const long long got = os::file_read(file, out, bytes, offset);
        if (got >= 0 || !opened_again(file)) return got;
    }
}

long long OpenFile::write(const void* in, size_t bytes, uint64_t offset) {
    for (;;) {
        const int file = descriptor_;
        const long long put = os::file_write(file, in, bytes, offset);
        if (put >= 0 || !opened_again(file)) return put;
    }
}

bool OpenFile::info(os::FileInfo& info) {
    for (;;) {
        const int file = descriptor_;
        if (os::file_info(file, info)) return true;
        if (!opened_again(file)) return false;
    }
}

bool OpenFile::truncate(uint64_t bytes) {
    for (;;) {
        const int file = descriptor_;
        if (os::file_truncate(file, bytes)) return true;
        if (!opened_again(file)) return false;
    }
}

bool OpenFile::sync() {
    for (;;) {
        const int file = descriptor_;
        if (os::file_sync(file)) return true;
        if (!opened_again(file)) return false;
    }
}

}  // namespace jet2
