#include "record_file.h"

#include <psp2/kernel/sysmem.h>

#include <cstdint>
#include <cstdio>

#include "platform.h"

namespace host::native_host::vita {

bool read_frame_record_outside_heap(const std::filesystem::path& file, host::FrameRecord& record, std::string& err) {
    const std::string name = platform::file_path(file).string();
    std::FILE* in = std::fopen(name.c_str(), "rb");
    if (!in) {
        err = "cannot open " + file.string();
        return false;
    }
    long size = -1;
    if (std::fseek(in, 0, SEEK_END) == 0) size = std::ftell(in);
    if (size <= 0 || std::fseek(in, 0, SEEK_SET) != 0) {
        std::fclose(in);
        err = "cannot size " + file.string();
        return false;
    }
    // A user memblock's size is a multiple of 4 KiB (psp2/kernel/sysmem.h, SCE_KERNEL_MEMBLOCK_TYPE_USER_RW).
    const SceSize block_bytes = (SceSize(size) + 0xFFFu) & ~SceSize(0xFFFu);
    const SceUID uid = sceKernelAllocMemBlock("jsrf-replay-record", SCE_KERNEL_MEMBLOCK_TYPE_USER_RW, block_bytes, nullptr);
    void* base = nullptr;
    const int status = uid < 0 ? uid : sceKernelGetMemBlockBase(uid, &base);
    if (status < 0) {
        std::fclose(in);
        if (uid >= 0) sceKernelFreeMemBlock(uid);
        char text[160];
        std::snprintf(text, sizeof text, "cannot allocate a %u-byte memblock for %s: 0x%08X", unsigned(block_bytes),
                      file.filename().string().c_str(), unsigned(status));
        err = text;
        return false;
    }
    const size_t read = std::fread(base, 1, size_t(size), in);
    std::fclose(in);
    bool ok = read == size_t(size);
    if (!ok) err = "read error on " + file.string();
    if (ok && !host::parse_frame_record(static_cast<const uint8_t*>(base), size_t(size), record, err)) {
        err = file.string() + ": " + err;
        ok = false;
    }
    sceKernelFreeMemBlock(uid);
    return ok;
}

}  // namespace host::native_host::vita
