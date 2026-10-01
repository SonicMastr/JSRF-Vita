#include "xbe/xbe.h"

#include <cstring>

namespace host::xbe {
namespace {

constexpr uint64_t kMaxTlsBytes = 0x100000;  // 1 MiB cap on the per-thread TLS block

bool rd32(std::span<const uint8_t> f, uint64_t off, uint32_t& v) {
    if (off + 4 > f.size()) return false;
    std::memcpy(&v, f.data() + off, 4);
    return true;
}

bool rd16(std::span<const uint8_t> f, uint64_t off, uint16_t& v) {
    if (off + 2 > f.size()) return false;
    std::memcpy(&v, f.data() + off, 2);
    return true;
}

}  // namespace

std::span<const uint8_t> Image::bytes_at(uint32_t va, uint32_t len) const {
    if (va >= base && uint64_t(va - base) + len <= size_of_headers) {
        const uint64_t off = va - base;
        if (off + len <= file.size()) return file.subspan(size_t(off), len);
        return {};
    }
    for (const Section& s : sections) {
        if (va >= s.virtual_address && uint64_t(va) + len <= uint64_t(s.virtual_address) + s.raw_size) {
            const uint64_t off = uint64_t(s.raw_address) + (va - s.virtual_address);
            if (off + len <= file.size()) return file.subspan(size_t(off), len);
        }
    }
    return {};
}

const Section* Image::section_containing(uint32_t va) const {
    for (const Section& s : sections) {
        if (va >= s.virtual_address && uint64_t(va) < uint64_t(s.virtual_address) + s.virtual_size) return &s;
    }
    return nullptr;
}

bool parse(std::span<const uint8_t> f, Image& img, std::string& err) {
    img = Image{};
    img.file = f;
    uint32_t magic = 0;
    if (!rd32(f, 0, magic) || magic != kMagic) {
        err = "not an XBE (bad magic)";
        return false;
    }
    if (f.size() < 0x178) {
        err = "XBE header truncated";
        return false;
    }
    uint32_t enc_entry = 0, enc_thunk = 0, num_sections = 0, section_headers = 0, num_libs = 0, libs_addr = 0;
    rd32(f, 0x104, img.base);
    rd32(f, 0x108, img.size_of_headers);
    rd32(f, 0x10C, img.size_of_image);
    rd32(f, 0x118, img.cert_address);
    rd32(f, 0x11C, num_sections);
    rd32(f, 0x120, section_headers);
    rd32(f, 0x128, enc_entry);
    rd32(f, 0x12C, img.tls_address);
    rd32(f, 0x130, img.stack_size);
    rd32(f, 0x158, enc_thunk);
    rd32(f, 0x160, num_libs);
    rd32(f, 0x164, libs_addr);
    if (img.size_of_headers > f.size()) {
        err = "XBE header size exceeds file size";
        return false;
    }
    auto hdr_off = [&](uint32_t va, uint32_t len, uint64_t& off) {
        if (va < img.base) return false;
        off = va - img.base;
        return off + len <= img.size_of_headers;
    };

    for (uint32_t i = 0; i < num_sections; ++i) {
        uint64_t off = 0;
        if (!hdr_off(section_headers + i * kSectionHeaderSize, kSectionHeaderSize, off)) {
            err = "section header out of range";
            return false;
        }
        Section s;
        uint32_t name_va = 0;
        rd32(f, off + 0x00, s.flags);
        rd32(f, off + 0x04, s.virtual_address);
        rd32(f, off + 0x08, s.virtual_size);
        rd32(f, off + 0x0C, s.raw_address);
        rd32(f, off + 0x10, s.raw_size);
        rd32(f, off + 0x14, name_va);
        uint64_t name_off = 0;
        if (hdr_off(name_va, 1, name_off)) {
            while (name_off < img.size_of_headers && f[size_t(name_off)] != 0 && s.name.size() < 64) {
                s.name.push_back(char(f[size_t(name_off++)]));
            }
        }
        if (uint64_t(s.raw_address) + s.raw_size > f.size()) {
            err = "section " + s.name + " raw data out of range";
            return false;
        }
        img.sections.push_back(std::move(s));
    }

    uint64_t c = 0;
    if (!hdr_off(img.cert_address, 0xB0, c)) {
        err = "certificate out of range";
        return false;
    }
    rd32(f, c + 0x08, img.cert.title_id);
    for (int i = 0; i < 40; ++i) {
        uint16_t ch = 0;
        rd16(f, c + 0x0C + 2 * i, ch);
        if (ch == 0) break;
        img.cert.title_name.push_back(char16_t(ch));
    }
    rd32(f, c + 0x9C, img.cert.allowed_media);
    rd32(f, c + 0xA0, img.cert.region);
    rd32(f, c + 0xA4, img.cert.ratings);
    rd32(f, c + 0xA8, img.cert.disk_number);
    rd32(f, c + 0xAC, img.cert.version);

    for (uint32_t i = 0; i < num_libs; ++i) {
        uint64_t off = 0;
        if (!hdr_off(libs_addr + i * 16, 16, off)) {
            err = "library version table out of range";
            return false;
        }
        LibraryVersion lib;
        for (int k = 0; k < 8 && f[size_t(off + k)] != 0; ++k) lib.name.push_back(char(f[size_t(off + k)]));
        rd16(f, off + 8, lib.major);
        rd16(f, off + 10, lib.minor);
        rd16(f, off + 12, lib.build);
        rd16(f, off + 14, lib.flags);
        img.libraries.push_back(std::move(lib));
    }

    auto executable = [&](uint32_t va) {
        const Section* s = img.section_containing(va);
        return s && (s->flags & kSectionExecutable);
    };
    if (executable(enc_entry ^ kEntryKeyRetail)) {
        img.entry_point = enc_entry ^ kEntryKeyRetail;
        img.kernel_thunk_address = enc_thunk ^ kThunkKeyRetail;
    } else if (executable(enc_entry ^ kEntryKeyDebug)) {
        img.entry_point = enc_entry ^ kEntryKeyDebug;
        img.kernel_thunk_address = enc_thunk ^ kThunkKeyDebug;
        img.debug_keys = true;
    } else {
        err = "entry point does not decode to an executable section with the retail or debug key";
        return false;
    }
    if (!img.section_containing(img.kernel_thunk_address)) {
        err = "kernel thunk table is not inside any section";
        return false;
    }

    if (img.tls_address != 0) {
        const auto t = img.bytes_at(img.tls_address, 24);
        if (t.size() != 24) {
            err = "TLS directory is not file-backed";
            return false;
        }
        Tls tls{};
        std::memcpy(&tls, t.data(), 24);
        // The XBE is untrusted: the template is later copied into an allocation sized by
        // tls_block_size(), so reject anything that would wrap that math or is not file-backed.
        if (tls.raw_end < tls.raw_start) {
            err = "TLS data range is inverted (raw end < raw start)";
            return false;
        }
        if (uint64_t(tls.raw_end - tls.raw_start) + tls.zero_fill + 15 > kMaxTlsBytes) {
            err = "TLS block is too large";
            return false;
        }
        if (tls.raw_end > tls.raw_start && img.bytes_at(tls.raw_start, tls.raw_end - tls.raw_start).empty()) {
            err = "TLS data template is not file-backed";
            return false;
        }
        img.tls = tls;
    }
    return true;
}

int32_t tls_index(const Tls& t) {
    const uint32_t aligned = ((t.raw_end - t.raw_start) + t.zero_fill + 15) & ~15u;
    return -int32_t((aligned + 4) / 4);
}

uint32_t tls_block_size(const Tls& t) {
    return (((t.raw_end - t.raw_start) + t.zero_fill + 15) & ~15u) + 4;
}

}  // namespace host::xbe
