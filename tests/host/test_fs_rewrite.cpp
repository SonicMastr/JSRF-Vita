#include <doctest/doctest.h>
#include <cstring>
#include <vector>

#include "patch/exec_arena.h"
#include "patch/fs_rewrite.h"
#include "runtime/fs_tls.h"

using namespace host::patch;

namespace {

// Copies `code` into executable memory, rewrites the fs: instruction at `site_off`, and returns the code.
uint8_t* make_rewritten(ExecArena& arena, std::vector<uint8_t> code, size_t site_off, size_t len) {
    uint8_t* p = arena.alloc(code.size());
    std::memcpy(p, code.data(), code.size());
    std::string err;
    REQUIRE_MESSAGE(rewrite_fs_site(p + site_off, len, arena, host::runtime::fake_kpcr_tls_slot(), err), err);
    return p;
}

uint32_t call(uint8_t* p) {
    return reinterpret_cast<uint32_t(__cdecl*)()>(p)();
}

}  // namespace

TEST_CASE("decode_fs recognises the supported forms and rejects others") {
    // 64 A1 28 00 00 00 = mov eax, fs:[0x28]: FS prefix, A1 (mov eax, moffs32), absolute address 0x28.
    auto a = decode_fs(std::vector<uint8_t>{0x64, 0xA1, 0x28, 0, 0, 0});
    REQUIRE(a);
    CHECK(a->op == FsOp::Load32);
    CHECK(a->reg == 0);
    CHECK(a->disp == 0x28);
    CHECK(a->length == 6);

    auto b = decode_fs(std::vector<uint8_t>{0x64, 0x8B, 0x0D, 0x04, 0, 0, 0});   // mov ecx, fs:[4]
    REQUIRE(b);
    CHECK(b->reg == 1);  // modrm 0x0D = mod 00, reg 001 (ECX), rm 101 ([disp32])
    CHECK(b->length == 7);

    auto c = decode_fs(std::vector<uint8_t>{0x64, 0x0F, 0xB6, 0x05, 0x24, 0, 0, 0});   // movzx eax, byte fs:[0x24]
    REQUIRE(c);
    CHECK(c->op == FsOp::LoadZx8);
    CHECK(c->length == 8);

    // Unsupported forms. FF 35 = push [disp32] (opcode not handled); 8B 0C 85 = SIB addressing (register
    // relative); 8B 25 would load into ESP (modrm 0x25 = reg 100), which the stub encodings cannot express.
    CHECK_FALSE(decode_fs(std::vector<uint8_t>{0x64, 0xFF, 0x35, 0, 0, 0, 0}));        // push fs:[0]
    CHECK_FALSE(decode_fs(std::vector<uint8_t>{0x64, 0x8B, 0x0C, 0x85, 0, 0, 0, 0}));  // mov ecx, fs:[eax*4]
    CHECK_FALSE(decode_fs(std::vector<uint8_t>{0x64, 0x8B, 0x25, 0x04, 0, 0, 0}));     // mov esp, fs:[4]
}

TEST_CASE("rewritten fs: loads and stores hit the fake KPCR and preserve flags") {
    ExecArena arena;
    alignas(16) static uint8_t kpcr[0x100];
    std::memset(kpcr, 0, sizeof kpcr);
    const uint32_t v28 = 0xCAFEBABE, v04 = 0x11223344;
    std::memcpy(kpcr + 0x28, &v28, 4);
    std::memcpy(kpcr + 0x04, &v04, 4);
    kpcr[0x24] = 0x7F;  // a single byte, to test the zero-extending byte load
    host::runtime::set_current_fake_kpcr(kpcr);

    // mov eax, fs:[0x28]; ret
    CHECK(call(make_rewritten(arena, {0x64, 0xA1, 0x28, 0, 0, 0, 0xC3}, 0, 6)) == 0xCAFEBABE);
    // mov ecx, fs:[0x4]; mov eax, ecx; ret
    CHECK(call(make_rewritten(arena, {0x64, 0x8B, 0x0D, 0x04, 0, 0, 0, 0x89, 0xC8, 0xC3}, 0, 7)) == 0x11223344);
    // mov eax, -1; movzx eax, byte fs:[0x24]; ret  -> the upper bits of EAX must be cleared (0x7F, not 0xFFFFFF7F)
    CHECK(call(make_rewritten(arena, {0xB8, 0xFF, 0xFF, 0xFF, 0xFF, 0x64, 0x0F, 0xB6, 0x05, 0x24, 0, 0, 0, 0xC3}, 5, 8)) ==
          0x7F);
    // Stores: the source register must be preserved and the value must land in the KPCR memory.
    // mov ecx, 0x12345678; mov fs:[0x30], ecx; ret
    call(make_rewritten(arena, {0xB9, 0x78, 0x56, 0x34, 0x12, 0x64, 0x89, 0x0D, 0x30, 0, 0, 0, 0xC3}, 5, 7));
    uint32_t v30 = 0;
    std::memcpy(&v30, kpcr + 0x30, 4);
    CHECK(v30 == 0x12345678);
    // mov eax, 0xA5A5A5A5; mov fs:[0x34], eax; ret  (EAX source: the stub must pick another scratch register)
    call(make_rewritten(arena, {0xB8, 0xA5, 0xA5, 0xA5, 0xA5, 0x64, 0xA3, 0x34, 0, 0, 0, 0xC3}, 5, 6));
    uint32_t v34 = 0;
    std::memcpy(&v34, kpcr + 0x34, 4);
    CHECK(v34 == 0xA5A5A5A5);
    // stc (F9, set carry); mov eax, fs:[0x28]; setc al (0F 92 C0); movzx eax, al (0F B6 C0); ret
    // -> carry survives the stub
    CHECK(call(make_rewritten(arena, {0xF9, 0x64, 0xA1, 0x28, 0, 0, 0, 0x0F, 0x92, 0xC0, 0x0F, 0xB6, 0xC0, 0xC3}, 1, 6)) ==
          1);
}

TEST_CASE("rewrite_fs_site refuses unsupported bytes") {
    ExecArena arena;
    uint8_t* p = arena.alloc(8);
    const uint8_t push_fs0[7] = {0x64, 0xFF, 0x35, 0, 0, 0, 0};  // push fs:[0]: not a supported form
    std::memcpy(p, push_fs0, 7);
    std::string err;
    CHECK_FALSE(rewrite_fs_site(p, 7, arena, host::runtime::fake_kpcr_tls_slot(), err));
    CHECK(err.find("unsupported") != std::string::npos);
    CHECK(std::memcmp(p, push_fs0, 7) == 0);   // untouched
}
