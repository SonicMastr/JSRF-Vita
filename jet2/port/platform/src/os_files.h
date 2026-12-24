// The file calls of the OS interface: sceIo on the Vita, POSIX on a PC. Paths are UTF-8 with forward slashes, already
// mapped (paths.h).
#pragma once

#include <stddef.h>
#include <stdint.h>

#include <string>
#include <vector>

#include "os.h"

namespace jet2::os {

enum class FileError { None, NotFound, PathNotFound, Exists, Access, NotEmpty, NoSpace, Other };

struct FileInfo {
    bool directory;
    bool read_only;
    uint64_t bytes;
    CivilTime created, accessed, modified;  // UTC
};

constexpr unsigned kFileRead = 1;
constexpr unsigned kFileWrite = 2;
constexpr unsigned kFileCreate = 4;
constexpr unsigned kFileTruncate = 8;
constexpr unsigned kFileExclusive = 16;

// A file descriptor, or -1 with error set.
int file_open(const char* path, unsigned flags, FileError* error);
void file_close(int file);
// Reads and writes at an offset (the descriptor's own position is not used, so threads can share it); -1: failed.
long long file_read(int file, void* out, size_t bytes, uint64_t offset);
long long file_write(int file, const void* in, size_t bytes, uint64_t offset);
bool file_info(int file, FileInfo& info);
bool file_truncate(int file, uint64_t bytes);
bool file_sync(int file);
// After a call on the file failed: whether the system closed it. The Vita does that to every file open below ux0: when
// the console is suspended (the PS button, sleep): each call then fails with ENODEV, 0x80010013, but for the close
// (SDK, "Programming Startup Guide", file descriptors and ux0:). open_file.h opens such a file again.
bool file_gone(int file);

bool path_info(const char* path, FileInfo& info);
bool make_directory(const char* path, FileError* error);
bool remove_directory(const char* path, FileError* error);
bool remove_file(const char* path, FileError* error);
bool rename_path(const char* from, const char* to, FileError* error);
// The names in a folder, without "." and ".."; false when it is not a folder.
bool list_directory(const char* path, std::vector<std::string>& names);

}  // namespace jet2::os
