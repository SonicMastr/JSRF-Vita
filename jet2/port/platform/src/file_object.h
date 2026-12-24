// The object behind a file handle, shared by the synchronous calls (files.cpp) and the I/O worker (overlapped.cpp).
#pragma once

#include <windows.h>

#include <string>

#include "kernel.h"
#include "open_file.h"
#include "os.h"
#include "os_files.h"

namespace jet2 {

struct File : Object {
    // open_flags: what file_open got (kFileRead...); flags: CreateFile's.
    File(int descriptor, std::string where, unsigned open_flags, DWORD flags);
    ~File() override;

    // Nothing waits on a file handle (the game and host wait on events).
    bool waitable() const override { return false; }
    bool signaled_for(const ThreadObject&) const override { return false; }

    OpenFile data;
    const std::string path;
    const bool overlapped;
    const bool delete_on_close;
    os::Mutex* const position_mutex;  // guards position
    uint64_t position = 0;
};

// The size of an open file; 0 when it cannot be read.
uint64_t file_bytes(File& file);

// The Win32 error for a file error.
DWORD win32_error(os::FileError error);

}  // namespace jet2
