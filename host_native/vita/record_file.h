#pragma once
// Reading a FrameList recording on the PS Vita without holding the file in the newlib heap (spec M17-D18; the D15.5
// replays of 2026-10-18). A heavy frame's recording is about 21 MB, and host::read_frame_record_file reads the whole
// file into a vector before parsing it into a record of about the same size: 42 MB at once, past the native host's
// 40 MiB heap (vita/budget.h). Here the file goes into a memblock of its own, freed once the record is parsed, so the
// heap holds only the parsed record.
#include <filesystem>
#include <string>

#include "frame_record.h"

namespace host::native_host::vita {

// host::read_frame_record_file with the file's bytes in a USER_RW memblock (rounded up to 4 KiB) instead of the heap.
// False with `err` set when the file cannot be opened or read, the memblock cannot be allocated, or the bytes are not a
// recording (parse_frame_record's reasons).
bool read_frame_record_outside_heap(const std::filesystem::path& file, host::FrameRecord& record, std::string& err);

}  // namespace host::native_host::vita
