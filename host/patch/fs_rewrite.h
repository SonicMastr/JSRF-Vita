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

constexpr uint32_t kTebTlsSlotsOffset = 0xE10;  // TEB.TlsSlots on 32-bit Windows

enum class FsOp : uint8_t { Load32, LoadZx8, LoadZx16, Store32 };

struct FsInstr {
    FsOp op;
    uint8_t reg;     // x86 register number of the destination (loads) or source (stores)
    uint32_t disp;   // fs: displacement
    uint8_t length;  // instruction length in bytes
};

// Decodes one of the supported fs:-prefixed forms at the start of `bytes`; nullopt otherwise.
std::optional<FsInstr> decode_fs(std::span<const uint8_t> bytes);

// Machine code that performs `in` against the fake KPCR stored in TLS slot `tls_slot`, ending in RET.
std::vector<uint8_t> build_fs_stub(const FsInstr& in, uint32_t tls_slot);

// Replaces the `length`-byte instruction at `site` with CALL <stub> + NOPs. On failure leaves `site`
// untouched, returns false and sets err.
bool rewrite_fs_site(uint8_t* site, size_t length, ExecArena& arena, uint32_t tls_slot, std::string& err);

}  // namespace host::patch
