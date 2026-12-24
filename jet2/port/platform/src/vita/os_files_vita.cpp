// The file calls on the PS Vita: sceIo (psp2/io/fcntl.h, stat.h, dirent.h). Error codes are 0x80010000 | errno
// (System Internals Guide, "Error codes": ENOENT 0x80010002, EEXIST 0x80010011, ENOTEMPTY 0x8001005A). Positional
// reads and writes let threads share a descriptor. Link with SceIofilemgr.
#include <psp2/io/dirent.h>
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>

#include <string.h>

#include "../os_files.h"

namespace jet2::os {
namespace {

FileError error_of(int code) {
    switch (code & 0xffff) {
        case 2: return FileError::NotFound;       // ENOENT
        case 17: return FileError::Exists;        // EEXIST
        case 1:                                   // EPERM
        case 13:                                  // EACCES
        case 21:                                  // EISDIR
        case 30: return FileError::Access;        // EROFS
        case 20: return FileError::PathNotFound;  // ENOTDIR
        case 28: return FileError::NoSpace;       // ENOSPC
        case 90: return FileError::NotEmpty;      // ENOTEMPTY
        default: return FileError::Other;
    }
}

// Times from the file system, taken as UTC.
CivilTime civil(const SceDateTime& from) {
    return {from.year,   from.month,  from.day, from.hour, from.minute,
            from.second, (int)(from.microsecond / 1000)};
}

void fill(const SceIoStat& from, FileInfo& to) {
    to.directory = SCE_S_ISDIR(from.st_mode);
    to.read_only = false;
    to.bytes = (uint64_t)from.st_size;
    to.created = civil(from.st_ctime);
    to.accessed = civil(from.st_atime);
    to.modified = civil(from.st_mtime);
}

bool done(int result, FileError* error) {
    if (result >= 0) return true;
    if (error) *error = error_of(result);
    return false;
}

}  // namespace

int file_open(const char* path, unsigned flags, FileError* error) {
    int sce = (flags & kFileWrite) ? ((flags & kFileRead) ? SCE_O_RDWR : SCE_O_WRONLY) : SCE_O_RDONLY;
    if (flags & kFileCreate) sce |= SCE_O_CREAT;
    if (flags & kFileTruncate) sce |= SCE_O_TRUNC;
    if (flags & kFileExclusive) sce |= SCE_O_EXCL;
    const SceUID fd = sceIoOpen(path, sce, 0666);
    if (fd < 0) {
        if (error) *error = error_of(fd);
        return -1;
    }
    return fd;
}

void file_close(int file) { sceIoClose(file); }

long long file_read(int file, void* out, size_t bytes, uint64_t offset) {
    const int got = sceIoPread(file, out, bytes, (SceOff)offset);
    return got < 0 ? -1 : got;
}

long long file_write(int file, const void* in, size_t bytes, uint64_t offset) {
    const int put = sceIoPwrite(file, in, bytes, (SceOff)offset);
    return put < 0 ? -1 : put;
}

bool file_info(int file, FileInfo& info) {
    SceIoStat status{};
    if (sceIoGetstatByFd(file, &status) < 0) return false;
    fill(status, info);
    return true;
}

bool file_truncate(int file, uint64_t bytes) {
    SceIoStat status{};
    status.st_size = (SceOff)bytes;
    return sceIoChstatByFd(file, &status, SCE_CST_SIZE) >= 0;
}

bool file_sync(int file) { return sceIoSyncByFd(file, 0) >= 0; }

bool file_gone(int file) {
    constexpr int kNoDevice = (int)0x80010013;  // SCE_ERROR_ERRNO_ENODEV
    SceIoStat status{};
    return sceIoGetstatByFd(file, &status) == kNoDevice;
}

bool path_info(const char* path, FileInfo& info) {
    SceIoStat status{};
    if (sceIoGetstat(path, &status) < 0) return false;
    fill(status, info);
    return true;
}

bool make_directory(const char* path, FileError* error) { return done(sceIoMkdir(path, 0777), error); }
bool remove_directory(const char* path, FileError* error) { return done(sceIoRmdir(path), error); }
bool remove_file(const char* path, FileError* error) { return done(sceIoRemove(path), error); }
bool rename_path(const char* from, const char* to, FileError* error) { return done(sceIoRename(from, to), error); }

bool list_directory(const char* path, std::vector<std::string>& names) {
    const SceUID dir = sceIoDopen(path);
    if (dir < 0) return false;
    SceIoDirent entry;
    memset(&entry, 0, sizeof entry);
    while (sceIoDread(dir, &entry) > 0) {
        if (strcmp(entry.d_name, ".") && strcmp(entry.d_name, "..")) names.emplace_back(entry.d_name);
        memset(&entry, 0, sizeof entry);
    }
    sceIoDclose(dir);
    return true;
}

}  // namespace jet2::os
