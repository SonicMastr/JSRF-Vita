#include "lockstep/game_patches.h"

#include <cstring>

#include "patch/exec_arena.h"
#include "patch/x86.h"
#include "symbols/csv.h"

namespace host::lockstep {
namespace {

std::string hex_bytes(const uint8_t* p, size_t n) {
    static const char* digits = "0123456789ABCDEF";
    std::string s;
    for (size_t i = 0; i < n; ++i) {
        s.push_back(digits[p[i] >> 4]);
        s.push_back(digits[p[i] & 15]);
    }
    return s;
}

const symbols::GamePatchSym* row_named(const std::vector<symbols::GamePatchSym>& rows, const std::string& name) {
    for (const symbols::GamePatchSym& r : rows) {
        if (r.name == name) return &r;
    }
    return nullptr;
}

}  // namespace

bool apply_game_patches(const std::vector<symbols::GamePatchSym>& rows, const std::vector<GameReplacement>& replacements,
                        loader::VaSpan mem, std::string& err, std::vector<patch::PatchRecord>* log) {
    for (const symbols::GamePatchSym& r : rows) {
        bool used = false;
        for (const GameReplacement& g : replacements) used = used || r.name == g.name;
        if (!used) {
            err = "symbols/game_patches.csv row " + r.name + " has no replacement";
            return false;
        }
    }
    for (const GameReplacement& g : replacements) {
        const symbols::GamePatchSym* r = row_named(rows, g.name);
        if (!r) {
            err = std::string("symbols/game_patches.csv has no row named ") + g.name;
            return false;
        }
        uint8_t* p = mem.ptr(r->address, uint32_t(r->bytes.size()));
        if (!p || r->bytes.size() < 5) {
            err = "game patch " + r->name + " at " + symbols::hex8(r->address) + " cannot be patched";
            return false;
        }
        if (std::memcmp(p, r->bytes.data(), r->bytes.size()) != 0) {
            err = "game patch " + r->name + " at " + symbols::hex8(r->address) + ": expected " +
                  hex_bytes(r->bytes.data(), r->bytes.size()) + ", found " + hex_bytes(p, r->bytes.size());
            return false;
        }
        const auto jmp = patch::encode_rel32(patch::kOpJmpRel32, uintptr_t(p), uintptr_t(g.function));
        if (log) log->push_back({r->address, std::vector<uint8_t>(p, p + jmp.size())});
        patch::write_with_nops(p, jmp, jmp.size());
        patch::flush_icache(p, jmp.size());
    }
    return true;
}

}  // namespace host::lockstep
