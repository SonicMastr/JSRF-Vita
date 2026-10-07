#include "patch/game_replacements.h"

#include <cstring>
#include <sstream>

#include "patch/exec_arena.h"
#include "patch/register_keeper.h"
#include "patch/x86.h"
#include "symbols/csv.h"

namespace host::patch {
namespace {

std::string trim(const std::string& s) {
    const size_t begin = s.find_first_not_of(" \t\r");
    if (begin == std::string::npos) return "";
    return s.substr(begin, s.find_last_not_of(" \t\r") - begin + 1);
}

}  // namespace

std::vector<uint8_t> parse_hex(const char* text) {
    std::vector<uint8_t> out;
    const size_t n = std::strlen(text);
    if (n % 2 != 0) return {};
    const auto digit = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        return -1;
    };
    for (size_t i = 0; i < n; i += 2) {
        const int hi = digit(text[i]), lo = digit(text[i + 1]);
        if (hi < 0 || lo < 0) return {};
        out.push_back(uint8_t(hi * 16 + lo));
    }
    return out;
}

std::string hex_bytes(const uint8_t* p, size_t n) {
    static const char* digits = "0123456789ABCDEF";
    std::string s;
    for (size_t i = 0; i < n; ++i) {
        s.push_back(digits[p[i] >> 4]);
        s.push_back(digits[p[i] & 15]);
    }
    return s;
}

std::vector<const game::Replacement*> default_replacements(const std::vector<game::Replacement>& table) {
    std::vector<const game::Replacement*> out;
    for (const game::Replacement& r : table)
        if (!r.planted) out.push_back(&r);
    return out;
}

std::optional<std::vector<const game::Replacement*>> choose_replacements(
    const std::string& text, const std::vector<game::Replacement>& table, std::string& err) {
    std::vector<bool> on(table.size());
    for (size_t i = 0; i < table.size(); ++i) on[i] = !table[i].planted;
    std::istringstream in(text);
    std::string line;
    for (int number = 1; std::getline(in, line); ++number) {
        line = trim(line);
        if (line.empty() || line[0] == '#') continue;
        if (line == "-*") {
            on.assign(table.size(), false);
            continue;
        }
        const bool enable = line[0] != '-';
        const std::string name = enable ? line : line.substr(1);
        bool found = false;
        for (size_t i = 0; i < table.size(); ++i) {
            if (name != table[i].name) continue;
            on[i] = enable;
            found = true;
        }
        if (!found) {
            err = "replacements: line " + std::to_string(number) + ": no replacement named " + name;
            return std::nullopt;
        }
    }
    std::vector<const game::Replacement*> out;
    for (size_t i = 0; i < table.size(); ++i) {
        if (!on[i]) continue;
        for (const game::Replacement* other : out) {
            if (other->address != table[i].address) continue;
            err = std::string("replacements: ") + table[i].name + " and " + other->name + " both replace " +
                  symbols::hex8(table[i].address);
            return std::nullopt;
        }
        out.push_back(&table[i]);
    }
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
