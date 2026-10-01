#pragma once
// Rewrites Xbox fs:[disp32] accesses into calls to stubs that use a per-thread fake KPCR (spec §6.2 step 5).
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "patch/exec_arena.h"

namespace host::patch {

// Offset of TEB.TlsSlots[0] from fs:[0] on 32-bit Windows. TlsSetValue(slot, v) writes the calling thread's
// TEB at 0xE10 + 4*slot, so generated code can read it with a single fs: load. Only slots 0..63 live here
// (spec §6.2 step 5); higher TLS indexes are indirect.
constexpr uint32_t kTebTlsSlotsOffset = 0xE10;

// The operation of a supported fs: instruction (spec §6.2 step 5): a 32-bit load, a zero-extending 8- or
// 16-bit load into a 32-bit register, or a 32-bit store.
enum class FsOp : uint8_t { Load32, LoadZx8, LoadZx16, Store32 };

struct FsInstr {
    FsOp op;
    uint8_t reg;     // x86 register number of the destination (loads) or source (stores)
    uint32_t disp;   // fs: displacement
    uint8_t length;  // instruction length in bytes
};

// Decodes one of the supported fs:-prefixed forms at the start of `bytes`; nullopt otherwise.
// Supported (spec §6.2 step 5): 64 A1/A3 moffs32, 64 8B/89 modrm disp32, 64 0F B6/B7 modrm disp32, where the
// modrm form is plain [disp32] (mod=00, rm=101). Anything register-relative is not rewritten statically.
std::optional<FsInstr> decode_fs(std::span<const uint8_t> bytes);

// Machine code that performs `in` against the fake KPCR stored in TLS slot `tls_slot`, ending in RET.
// The stub changes only the instruction's own register (plus a scratch register that it saves and
// restores for stores) and never the flags, so it can stand in for the original instruction anywhere.
std::vector<uint8_t> build_fs_stub(const FsInstr& in, uint32_t tls_slot);

// Replaces the `length`-byte instruction at `site` with CALL <stub> + NOPs (the CALL is 5 bytes, shorter
// than every supported fs: form, which are 6 to 8 bytes). On failure leaves `site`
// untouched, returns false and sets err.
bool rewrite_fs_site(uint8_t* site, size_t length, ExecArena& arena, uint32_t tls_slot, std::string& err);

}  // namespace host::patch
