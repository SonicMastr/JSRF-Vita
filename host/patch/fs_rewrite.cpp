#include "patch/fs_rewrite.h"

#include <cstring>

#include "patch/x86.h"
#include "symbols/csv.h"

namespace host::patch {
namespace {
constexpr uint8_t kEsp = 4;
}

std::optional<FsInstr> decode_fs(std::span<const uint8_t> b) {
    if (b.size() < 6 || b[0] != 0x64) return std::nullopt;
    auto d32 = [&](size_t i) {
        uint32_t v = 0;
        std::memcpy(&v, b.data() + i, 4);
        return v;
    };
    switch (b[1]) {
        case 0xA1:
            return FsInstr{FsOp::Load32, 0, d32(2), 6};
        case 0xA3:
            return FsInstr{FsOp::Store32, 0, d32(2), 6};
        case 0x8B:
        case 0x89: {
            if (b.size() < 7 || (b[2] & 0xC7) != 0x05) return std::nullopt;  // need mod=00 rm=101
            const uint8_t reg = (b[2] >> 3) & 7;
            if (reg == kEsp) return std::nullopt;
            return FsInstr{b[1] == 0x8B ? FsOp::Load32 : FsOp::Store32, reg, d32(3), 7};
        }
        case 0x0F: {
            if (b.size() < 8 || (b[2] != 0xB6 && b[2] != 0xB7) || (b[3] & 0xC7) != 0x05) return std::nullopt;
            const uint8_t reg = (b[3] >> 3) & 7;
            if (reg == kEsp) return std::nullopt;
            return FsInstr{b[2] == 0xB6 ? FsOp::LoadZx8 : FsOp::LoadZx16, reg, d32(4), 8};
        }
        default:
            return std::nullopt;
    }
}

std::vector<uint8_t> build_fs_stub(const FsInstr& in, uint32_t tls_slot) {
    const uint32_t teb_slot = kTebTlsSlotsOffset + 4 * tls_slot;
    std::vector<uint8_t> c;
    auto put32 = [&](uint32_t v) {
        for (int i = 0; i < 4; ++i) c.push_back(uint8_t(v >> (8 * i)));
    };
    auto load_kpcr = [&](uint8_t r) {  // mov r, fs:[teb_slot]
        c.push_back(0x64);
        c.push_back(0x8B);
        c.push_back(uint8_t(0x05 | (r << 3)));
        put32(teb_slot);
    };
    const uint8_t r = in.reg;
    switch (in.op) {
        case FsOp::Load32:  // mov r, [r + disp32]
            load_kpcr(r);
            c.push_back(0x8B);
            c.push_back(uint8_t(0x80 | (r << 3) | r));
            put32(in.disp);
            break;
        case FsOp::LoadZx8:
        case FsOp::LoadZx16:  // movzx r, byte/word [r + disp32]
            load_kpcr(r);
            c.push_back(0x0F);
            c.push_back(in.op == FsOp::LoadZx8 ? 0xB6 : 0xB7);
            c.push_back(uint8_t(0x80 | (r << 3) | r));
            put32(in.disp);
            break;
        case FsOp::Store32: {  // push s; mov s, kpcr; mov [s + disp32], r; pop s
            const uint8_t s = (r == 0) ? 1 : 0;
            c.push_back(uint8_t(0x50 + s));
            load_kpcr(s);
            c.push_back(0x89);
            c.push_back(uint8_t(0x80 | (r << 3) | s));
            put32(in.disp);
            c.push_back(uint8_t(0x58 + s));
            break;
        }
    }
    c.push_back(0xC3);  // ret
    return c;
}

bool rewrite_fs_site(uint8_t* site, size_t length, ExecArena& arena, uint32_t tls_slot, std::string& err) {
    if (tls_slot >= 64) {
        err = "fake KPCR TLS slot must be below 64";
        return false;
    }
    const auto in = decode_fs({site, length});
    if (!in || in->length != length) {
        err = "unsupported fs: instruction at " + symbols::hex8(uint32_t(uintptr_t(site)));
        return false;
    }
    const auto stub = build_fs_stub(*in, tls_slot);
    uint8_t* p = arena.alloc(stub.size());
    std::memcpy(p, stub.data(), stub.size());
    flush_icache(p, stub.size());
    const auto call = encode_rel32(kOpCallRel32, uintptr_t(site), uintptr_t(p));
    write_with_nops(site, call, length);
    flush_icache(site, length);
    return true;
}

}  // namespace host::patch
