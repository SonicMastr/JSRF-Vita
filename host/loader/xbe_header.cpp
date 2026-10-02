#include "loader/xbe_header.h"

#include <windows.h>

#include <algorithm>
#include <cstring>

namespace host::loader {
namespace {

constexpr size_t kELfanewOffset = 0x3C;   // IMAGE_DOS_HEADER.e_lfanew, at offset 0x3C in the DOS header

// Where the original NT headers sit in the saved page and how many bytes they take.
struct NtHeadersSpan {
    uint32_t offset = 0;
    uint32_t size = 0;
};

uint32_t align_up_8(uint32_t value) { return (value + 7u) & ~7u; }

// Reads a struct out of the saved page without assuming it is aligned.
template <typename T>
T read_at(const std::vector<uint8_t>& page, size_t offset) {
    T value{};
    std::memcpy(&value, page.data() + offset, sizeof value);
    return value;
}

// Finds the NT headers in the page as Windows mapped it: "MZ", e_lfanew, "PE\0\0", then the file header, optional
// header (SizeOfOptionalHeader bytes) and one IMAGE_SECTION_HEADER (40 bytes) per section. Also rejects a header
// whose data directories point into the page, because we are about to overwrite that page.
bool locate_nt_headers(const std::vector<uint8_t>& page, NtHeadersSpan& nt, std::string& err) {
    const auto dos = read_at<IMAGE_DOS_HEADER>(page, 0);
    const uint32_t e_lfanew = uint32_t(dos.e_lfanew);
    // The upper bound is checked first so that the addition cannot wrap for a garbage e_lfanew.
    if (dos.e_magic != IMAGE_DOS_SIGNATURE || e_lfanew < sizeof(IMAGE_DOS_HEADER) || e_lfanew > kHeaderPageSize ||
        e_lfanew + sizeof(DWORD) + sizeof(IMAGE_FILE_HEADER) > kHeaderPageSize ||
        read_at<DWORD>(page, e_lfanew) != IMAGE_NT_SIGNATURE) {
        err = "the existing page is not a valid PE header (no MZ / PE signature)";
        return false;
    }
    const auto file = read_at<IMAGE_FILE_HEADER>(page, e_lfanew + sizeof(DWORD));
    const uint32_t size = sizeof(DWORD) + sizeof(IMAGE_FILE_HEADER) + file.SizeOfOptionalHeader +
                          uint32_t(file.NumberOfSections) * sizeof(IMAGE_SECTION_HEADER);
    if (e_lfanew + size > kHeaderPageSize) {
        err = "the existing PE header does not fit in its page";
        return false;
    }
    nt = {e_lfanew, size};

    // The optional header must be a PE32 one. Its Magic is its first field, so it can only be read if the optional
    // header is at least that big (and then it lies inside the page, as checked above).
    const uint32_t optional_offset = e_lfanew + sizeof(DWORD) + sizeof(IMAGE_FILE_HEADER);
    if (file.SizeOfOptionalHeader < sizeof(WORD) ||
        read_at<WORD>(page, optional_offset + offsetof(IMAGE_OPTIONAL_HEADER32, Magic)) != IMAGE_NT_OPTIONAL_HDR32_MAGIC) {
        err = "the existing page is not a valid PE header (the optional header is not PE32)";
        return false;
    }

    // Data directories live at the end of the optional header: IMAGE_OPTIONAL_HEADER32::DataDirectory, preceded by
    // the NumberOfRvaAndSizes count. A header too small to hold the count has no directories to scan.
    constexpr uint32_t kDirectoriesOffset = offsetof(IMAGE_OPTIONAL_HEADER32, DataDirectory);
    if (file.SizeOfOptionalHeader < kDirectoriesOffset) return true;
    const uint32_t declared =
        read_at<DWORD>(page, optional_offset + offsetof(IMAGE_OPTIONAL_HEADER32, NumberOfRvaAndSizes));
    const uint32_t directories_room = (file.SizeOfOptionalHeader - kDirectoriesOffset) / sizeof(IMAGE_DATA_DIRECTORY);
    const uint32_t count = std::min({declared, directories_room, uint32_t(IMAGE_NUMBEROF_DIRECTORY_ENTRIES)});
    for (uint32_t i = 0; i < count; ++i) {
        const auto directory =
            read_at<IMAGE_DATA_DIRECTORY>(page, optional_offset + kDirectoriesOffset + i * sizeof(IMAGE_DATA_DIRECTORY));
        if (directory.Size != 0 && directory.VirtualAddress < kHeaderPageSize) {
            err = "data directory " + std::to_string(i) + " of the existing PE header points into the header page (RVA " +
                  std::to_string(directory.VirtualAddress) + ")";
            return false;
        }
    }
    return true;
}

}  // namespace

bool install_xbe_header(uint8_t* page, std::span<const uint8_t> xbe_header, std::vector<uint8_t>& saved_page,
                        std::string& err) {
    if (xbe_header.empty() || xbe_header.size() > kHeaderPageSize) {
        err = "an XBE header of " + std::to_string(xbe_header.size()) + " bytes does not fit the 0x1000-byte header page";
        return false;
    }
    if (xbe_header.size() < sizeof(IMAGE_DOS_HEADER)) {
        err = "an XBE header of " + std::to_string(xbe_header.size()) + " bytes is smaller than the 0x40-byte DOS header";
        return false;
    }

    // Validate everything first. The page is readable as Windows mapped it, so a refusal changes nothing,
    // not even its protection.
    const std::vector<uint8_t> original(page, page + kHeaderPageSize);
    NtHeadersSpan nt;
    if (!locate_nt_headers(original, nt, err)) return false;
    const uint32_t new_nt_offset = align_up_8(uint32_t(xbe_header.size()));
    if (new_nt_offset + nt.size > kHeaderPageSize) {
        err = "an XBE header of " + std::to_string(xbe_header.size()) + " bytes plus the " + std::to_string(nt.size) +
              "-byte PE NT headers does not fit the 0x1000-byte header page";
        return false;
    }
    DWORD old_protect = 0;
    if (!VirtualProtect(page, kHeaderPageSize, PAGE_READWRITE, &old_protect)) {
        err = "cannot make the header page writable (error " + std::to_string(GetLastError()) + ")";
        return false;
    }
    saved_page = original;

    // The finished page, built on the side: XBE header, "MZ", e_lfanew, NT headers copy, zeros elsewhere.
    std::vector<uint8_t> hybrid(kHeaderPageSize, 0);
    std::memcpy(hybrid.data(), xbe_header.data(), xbe_header.size());
    const WORD dos_magic = IMAGE_DOS_SIGNATURE;
    std::memcpy(hybrid.data(), &dos_magic, sizeof dos_magic);
    std::memcpy(hybrid.data() + kELfanewOffset, &new_nt_offset, sizeof new_nt_offset);
    std::memcpy(hybrid.data() + new_nt_offset, original.data() + nt.offset, nt.size);

    // Other threads can run while we write (the process is already multi-threaded: SDL, the kernel's timers), and
    // Windows reads this page whenever any of them dispatches an exception. So the page must hold a valid MZ,
    // e_lfanew and NT headers at every moment:
    //  1. the NT headers copy goes to its new offset first (nothing points at it yet);
    //  2. e_lfanew is switched to it with one aligned 4-byte store, so a reader sees the old or the new pointer,
    //     never a mix; both lead to complete NT headers;
    //  3. only then are the XBE bytes written around "MZ" (0x00-0x01) and e_lfanew (0x3C-0x3F), which are never
    //     cleared, and the rest of the page zeroed.
    const auto copy_from_hybrid = [&](uint32_t from, uint32_t to) {
        std::memcpy(page + from, hybrid.data() + from, to - from);
    };
    copy_from_hybrid(new_nt_offset, new_nt_offset + nt.size);
    static_assert(sizeof(LONG) == sizeof(uint32_t));
    InterlockedExchange(reinterpret_cast<volatile LONG*>(page + kELfanewOffset), LONG(new_nt_offset));
    copy_from_hybrid(2, uint32_t(kELfanewOffset));                    // rest of the XBE magic, then the RSA signature
    copy_from_hybrid(uint32_t(kELfanewOffset) + 4, new_nt_offset);    // XBE header from 0x40, then padding zeros
    copy_from_hybrid(new_nt_offset + nt.size, kHeaderPageSize);       // zeros after the NT headers copy
    return true;
}

}  // namespace host::loader
