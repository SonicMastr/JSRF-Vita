// Overlapped reads and writes, done by one I/O worker thread in the order they are asked for.
#pragma once

#include <windows.h>

#include "file_object.h"

namespace jet2 {

// ReadFile and WriteFile with an OVERLAPPED on a FILE_FLAG_OVERLAPPED handle.
BOOL read_later(File& file, void* out, DWORD bytes, DWORD* done, OVERLAPPED* overlapped);
BOOL write_later(File& file, const void* in, DWORD bytes, DWORD* done, OVERLAPPED* overlapped);
// Marks an OVERLAPPED done by a call that completed before returning, and sets its event.
void complete_at_once(OVERLAPPED* overlapped, DWORD bytes, bool end_of_file);

}  // namespace jet2
