#include "patch/fs_rewrite.h"

#include <cstring>

#include "patch/x86.h"
#include "symbols/csv.h"

namespace host::patch {
namespace {
// x86 register number of ESP. Encoded as 4 in a modrm reg/rm field, where rm=4 means "a SIB byte follows"
// rather than "register ESP", so the plain [r + disp32] stub encodings below cannot express it. Also, a
// load into ESP or a store of ESP would be wrong across the stub's CALL/PUSH. Sites using it are refused.
constexpr uint8_t kEsp = 4;
}

std::optional<FsInstr> decode_fs(std::span<const uint8_t> b) {
    // 0x64 is the FS segment-override prefix; the shortest supported form is 6 bytes (64 A1 disp32).
    if (b.size() < 6 || b[0] != 0x64) return std::nullopt;
    auto d32 = [&](size_t i) {
        uint32_t v = 0;
        std::memcpy(&v, b.data() + i, 4);
        return v;
    };
    switch (b[1]) {
        // moffs forms: A1 = mov eax, fs:[disp32]; A3 = mov fs:[disp32], eax. Always register 0 (EAX), 6 bytes.
        case 0xA1:
            return FsInstr{FsOp::Load32, 0, d32(2), 6};
        case 0xA3:
            return FsInstr{FsOp::Store32, 0, d32(2), 6};
        // 8B = mov r32, r/m32 (load); 89 = mov r/m32, r32 (store). 64 <op> <modrm> <disp32> = 7 bytes.
        // modrm = mod(2 bits) | reg(3) | rm(3). Mask 0xC7 keeps mod and rm and ignores reg, and 0x05 is
        // mod=00, rm=101, which in 32-bit mode means "absolute [disp32]" with no base register.
        // The reg field (bits 5..3) is the value register.
        case 0x8B:
        case 0x89: {
            if (b.size() < 7 || (b[2] & 0xC7) != 0x05) return std::nullopt;  // need mod=00 rm=101
            const uint8_t reg = (b[2] >> 3) & 7;
            if (reg == kEsp) return std::nullopt;
            return FsInstr{b[1] == 0x8B ? FsOp::Load32 : FsOp::Store32, reg, d32(3), 7};
        }
        // 0F B6 = movzx r32, r/m8; 0F B7 = movzx r32, r/m16. 64 0F <op> <modrm> <disp32> = 8 bytes, same
        // modrm rules as above. The CRT's IRQL read (0x17E3F8) is 64 0F B6 05 24 00 00 00 (spec §4).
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
    // Address of this thread's fake-KPCR pointer, relative to fs:[0] (the Windows TEB).
    const uint32_t teb_slot = kTebTlsSlotsOffset + 4 * tls_slot;
    std::vector<uint8_t> c;
    auto put32 = [&](uint32_t v) {
        for (int i = 0; i < 4; ++i) c.push_back(uint8_t(v >> (8 * i)));
    };
    // Emits `mov r, fs:[teb_slot]` = 64 8B <modrm> <disp32>, with modrm 0x05|(r<<3) = mod 00, reg r, rm 101
    // (absolute disp32). This reads the fake-KPCR pointer from the Windows TEB, because fs: on Windows is
    // the TEB and only fs:[0] (the SEH chain) means the same as on Xbox. mov does not touch flags.
    auto load_kpcr = [&](uint8_t r) {  // mov r, fs:[teb_slot]
        c.push_back(0x64);
        c.push_back(0x8B);
        c.push_back(uint8_t(0x05 | (r << 3)));
        put32(teb_slot);
    };
    const uint8_t r = in.reg;
    switch (in.op) {
        // Loads reuse the destination register as the temporary that holds the KPCR pointer, so no other
        // register or flag is touched. modrm 0x80|(r<<3)|r = mod 10 ([base + disp32]), reg r, rm r.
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
        // A store must keep the source register r intact, so it needs a different register s to hold the KPCR
        // pointer. Use EAX unless r is EAX (then ECX); push/pop (50+reg / 58+reg) preserve s, and neither they
        // nor mov change the flags. 89 with modrm 0x80|(r<<3)|s = mov [s + disp32], r.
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
    // The site was replaced by a CALL, so RET resumes right after it, at the NOP padding.
    c.push_back(0xC3);  // ret
    return c;
}

bool rewrite_fs_site(uint8_t* site, size_t length, ExecArena& arena, uint32_t tls_slot, std::string& err) {
    // The stubs read the slot straight from TEB.TlsSlots, which only has 64 entries (see kTebTlsSlotsOffset).
    if (tls_slot >= 64) {
        err = "fake KPCR TLS slot must be below 64";
        return false;
    }
    const auto in = decode_fs({site, length});
    // The recorded length must match the decoded one, otherwise the site is not the instruction we think it is.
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
