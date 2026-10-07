#include "patch/game_replacements.h"

#include <cstring>

#include "patch/exec_arena.h"
#include "patch/register_keeper.h"
#include "patch/x86.h"
#include "symbols/csv.h"

namespace host::patch {
namespace {

std::vector<RowRef> refs_of(const std::vector<game::Replacement>& table) {
    std::vector<RowRef> refs;
    for (const game::Replacement& r : table) refs.push_back(RowRef{r.name, r.address, r.planted});
    return refs;
}

}  // namespace

std::vector<const game::Replacement*> default_replacements(const std::vector<game::Replacement>& table) {
    std::vector<const game::Replacement*> out;
    for (size_t i : default_rows(refs_of(table))) out.push_back(&table[i]);
    return out;
}

std::optional<std::vector<const game::Replacement*>> choose_replacements(
    const std::string& text, const std::vector<game::Replacement>& table, std::string& err) {
    const std::optional<std::vector<size_t>> chosen = choose_rows(text, refs_of(table), err);
    if (!chosen) return std::nullopt;
    std::vector<const game::Replacement*> out;
    for (size_t i : *chosen) out.push_back(&table[i]);
    return out;
}

bool apply_game_replacements(const std::vector<const game::Replacement*>& chosen,
                             const std::vector<const game::Replacement*>& ab, loader::VaSpan mem,
                             const std::function<uint32_t(uint32_t)>& route, ExecArena& stubs, std::string& err,
                             std::vector<PatchRecord>* log) {
    for (const game::Replacement* r : chosen) {
        const std::vector<uint8_t> expected = parse_hex(r->bytes);
        uint8_t* p = mem.ptr(r->address, uint32_t(expected.size()));
        const std::string row = std::string("game replacement ") + r->name + " at " + symbols::hex8(r->address);
        if (expected.empty()) {
            err = row + ": its bytes \"" + r->bytes + "\" are not an even number of hex digits";
            return false;
        }
        if (expected.size() < 5 || !p) {
            err = row + " cannot be patched (it needs at least 5 known bytes inside the image)";
            return false;
        }
        if (std::memcmp(p, expected.data(), expected.size()) != 0) {
            err = row + ": expected " + r->bytes + ", found " + hex_bytes(p, expected.size());
            return false;
        }
        bool compared = false;
        for (const game::Replacement* a : ab) compared = compared || a == r;
        const uint32_t target = route(uint32_t(uintptr_t(compared ? r->ab_entry : r->function)));
        uint8_t* stub = stubs.alloc(kRegisterKeepingStubBytes);
        flush_icache(stub, write_register_keeping_stub(stub, target, kept_call_of(*r)));
        const auto jmp = encode_rel32(kOpJmpRel32, uintptr_t(p), uintptr_t(stub));
        if (log) log->push_back({r->address, std::vector<uint8_t>(p, p + jmp.size())});
        write_with_nops(p, jmp, jmp.size());
        flush_icache(p, jmp.size());
    }
    return true;
}

}  // namespace host::patch
