// The file calls on a PC (the tests): POSIX.
#define _FILE_OFFSET_BITS 64

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include <atomic>
#include <chrono>
#include <mutex>
#include <set>
#include <thread>

#include "../os_files.h"
#include "os_std.h"

namespace jet2::os {
namespace {

std::atomic<unsigned> g_io_delay{0};

void io_delay() {
    if (const unsigned us = g_io_delay.load()) std::this_thread::sleep_for(std::chrono::microseconds(us));
}

// The files open now, and those of them a suspend closed (lose_open_files).
std::mutex g_files_mutex;
std::set<int> g_open, g_lost;

std::atomic<int> g_path_questions{0};

bool lost(int file) {
    std::lock_guard<std::mutex> lock(g_files_mutex);
    return g_lost.count(file) != 0;
}

FileError error_of(int code) {
    switch (code) {
        case ENOENT: return FileError::NotFound;
        case ENOTDIR: return FileError::PathNotFound;
        case EEXIST: return FileError::Exists;
        case EACCES:
        case EPERM:
        case EISDIR:
        case EROFS: return FileError::Access;
        case ENOTEMPTY: return FileError::NotEmpty;
        case ENOSPC: return FileError::NoSpace;
        default: return FileError::Other;
    }
}

CivilTime civil(time_t seconds) {
    tm parts{};
    gmtime_r(&seconds, &parts);
    return {parts.tm_year + 1900, parts.tm_mon + 1, parts.tm_mday, parts.tm_hour, parts.tm_min, parts.tm_sec, 0};
}

void fill(const struct stat& from, FileInfo& to) {
    to.directory = S_ISDIR(from.st_mode);
    to.read_only = !(from.st_mode & S_IWUSR);
    to.bytes = (uint64_t)from.st_size;
    to.created = civil(from.st_ctime);
    to.accessed = civil(from.st_atime);
    to.modified = civil(from.st_mtime);
}

bool done(int result, FileError* error) {
    if (result == 0) return true;
    if (error) *error = error_of(errno);
    return false;
}

}  // namespace

void set_io_delay(unsigned us) { g_io_delay = us; }

void lose_open_files() {
    std::lock_guard<std::mutex> lock(g_files_mutex);
    g_lost = g_open;
}

int file_open(const char* path, unsigned flags, FileError* error) {
    int posix = (flags & kFileWrite) ? ((flags & kFileRead) ? O_RDWR : O_WRONLY) : O_RDONLY;
    if (flags & kFileCreate) posix |= O_CREAT;
    if (flags & kFileTruncate) posix |= O_TRUNC;
    if (flags & kFileExclusive) posix |= O_EXCL;
    const int fd = open(path, posix | O_CLOEXEC, 0644);
    if (fd < 0) {
        if (error) *error = error_of(errno);
        return fd;
    }
    std::lock_guard<std::mutex> lock(g_files_mutex);
    g_open.insert(fd);
    return fd;
}

void file_close(int file) {
    std::lock_guard<std::mutex> lock(g_files_mutex);  // held over close: the number may be given out again at once
    g_open.erase(file);
    g_lost.erase(file);
    close(file);
}

long long file_read(int file, void* out, size_t bytes, uint64_t offset) {
    io_delay();
    if (lost(file)) return -1;
    return pread(file, out, bytes, (off_t)offset);
}

long long file_write(int file, const void* in, size_t bytes, uint64_t offset) {
    io_delay();
    if (lost(file)) return -1;
    return pwrite(file, in, bytes, (off_t)offset);
}

bool file_info(int file, FileInfo& info) {
    struct stat status;
    if (lost(file) || fstat(file, &status)) return false;
    fill(status, info);
    return true;
}

bool file_sync(int file) { return !lost(file) && fsync(file) == 0; }
bool file_gone(int file) { return lost(file); }

int count_path_questions() { return g_path_questions.exchange(0); }

bool path_info(const char* path, FileInfo& info) {
    ++g_path_questions;
    struct stat status;
    if (stat(path, &status)) return false;
    fill(status, info);
    return true;
}

bool make_directory(const char* path, FileError* error) { return done(mkdir(path, 0755), error); }
bool remove_directory(const char* path, FileError* error) { return done(rmdir(path), error); }
bool remove_file(const char* path, FileError* error) { return done(unlink(path), error); }
bool rename_path(const char* from, const char* to, FileError* error) { return done(rename(from, to), error); }

bool list_directory(const char* path, std::vector<std::string>& names) {
    ++g_path_questions;
    DIR* dir = opendir(path);
    if (!dir) return false;
    while (const dirent* entry = readdir(dir))
        if (strcmp(entry->d_name, ".") && strcmp(entry->d_name, "..")) names.emplace_back(entry->d_name);
    closedir(dir);
    return true;
}

}  // namespace jet2::os
