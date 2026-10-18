#include "patch/recompiled.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <iterator>
#include <sstream>
#include <utility>

#include "game/hybrid/recomp_rows.h"
#include "patch/game_replacements.h"
#include "patch/x86.h"
#include "symbols/csv.h"

namespace host::patch {
namespace {

constexpr uint32_t kJmpBytes = 5;

std::string trim(const std::string& s) {
    size_t b = 0, e = s.size();
    while (b < e && std::isspace(static_cast<unsigned char>(s[b]))) ++b;
    while (e > b && std::isspace(static_cast<unsigned char>(s[e - 1]))) --e;
    return s.substr(b, e - b);
}

// "f_0003CA20" (any case) -> 0x0003CA20.
std::optional<uint32_t> parse_name(const std::string& name) {
    if (name.size() != 10 || (name[0] != 'f' && name[0] != 'F') || name[1] != '_') return std::nullopt;
    uint32_t value = 0;
    for (size_t i = 2; i < name.size(); ++i) {
        const char ch = char(std::tolower(static_cast<unsigned char>(name[i])));
        uint32_t digit = 0;
        if (ch >= '0' && ch <= '9') digit = uint32_t(ch - '0');
        else if (ch >= 'a' && ch <= 'f') digit = uint32_t(ch - 'a' + 10);
        else return std::nullopt;
        value = value * 16 + digit;
    }
    return value;
}

bool is_padding(uint8_t b) {
    return b == 0xCC || b == 0x90;   // INT3 and NOP, MSVC's filler between functions
}

}  // namespace

std::optional<std::vector<game::recomp::DispatchEntry>> choose_recompiled(
    const std::string& value, std::span<const game::recomp::DispatchEntry> translations, std::string& err) {
    if (trim(value) == "all") return std::vector<game::recomp::DispatchEntry>(translations.begin(), translations.end());
    std::vector<game::recomp::DispatchEntry> out;
    std::istringstream in(value);
    std::string name;
    while (std::getline(in, name, ',')) {
        name = trim(name);
        if (name.empty()) continue;
        const std::optional<uint32_t> address = parse_name(name);
        const auto it = address ? std::lower_bound(translations.begin(), translations.end(), *address,
                                                   [](const auto& e, uint32_t a) { return e.address < a; })
                                : translations.end();
        if (it == translations.end() || it->address != *address) {
            err = "--recompiled: no translation named " + name;
            return std::nullopt;
        }
        out.push_back(*it);
    }
    std::sort(out.begin(), out.end(), [](const auto& a, const auto& b) { return a.address < b.address; });
    out.erase(std::unique(out.begin(), out.end(), [](const auto& a, const auto& b) { return a.address == b.address; }),
              out.end());
    return out;
}

RecompiledPlan plan_recompiled(std::span<const game::recomp::DispatchEntry> chosen,
                               std::span<const game::recomp::DispatchEntry> translations,
                               std::span<const uint32_t> starts, const std::function<uint32_t(uint32_t)>& size_of,
                               const std::function<std::span<const uint8_t>(uint32_t, uint32_t)>& original,
                               loader::VaSpan mem) {
    RecompiledPlan plan;
    const auto owned_by_another_patch = [&](uint32_t address) {
        const uint8_t* now = mem.ptr(address, kJmpBytes);
        const std::span<const uint8_t> file = original(address, kJmpBytes);
        return !now || file.size() != kJmpBytes || std::memcmp(now, file.data(), kJmpBytes) != 0;
    };
    // Each translation's entry, with the furthest end of the code decoded from any entry at or below it: one lookup
    // then says whether an address lies inside an earlier entry's code.
    std::vector<std::pair<uint32_t, uint32_t>> code_ends;   // (entry, furthest end of code up to it)
    code_ends.reserve(translations.size());
    for (const game::recomp::DispatchEntry& e : translations) code_ends.emplace_back(e.address, e.address + e.code_bytes);
    std::sort(code_ends.begin(), code_ends.end());
    for (size_t i = 1; i < code_ends.size(); ++i)
        code_ends[i].second = std::max(code_ends[i].second, code_ends[i - 1].second);
    const auto inside_other_code = [&](uint32_t address) {
        const auto at_or_after = std::lower_bound(code_ends.begin(), code_ends.end(), std::make_pair(address, 0u));
        return at_or_after != code_ends.begin() && std::prev(at_or_after)->second > address;
    };
    // The entries only translations reach: always on, never patched.
    for (const game::recomp::DispatchEntry& row : translations) {
        if (row.flags & game::recomp::kEntryCallOnly) continue;
        if ((row.flags & game::recomp::kEntryFunctionStart) && owned_by_another_patch(row.address)) {
            plan.owned.push_back(row.address);
            continue;
        }
        plan.on.push_back(row);
    }
    for (const game::recomp::DispatchEntry& row : chosen) {
        if (!(row.flags & game::recomp::kEntryCallOnly)) continue;   // taken above
        if (owned_by_another_patch(row.address)) {
            plan.owned.push_back(row.address);
            continue;
        }
        const uint8_t* now = mem.ptr(row.address, kJmpBytes);
        plan.on.push_back(row);
        if (inside_other_code(row.address)) {
            plan.inside.push_back(row.address);
            continue;
        }
        // The next known start after this one: a JMP's 5 bytes must not reach it.
        const auto next = std::upper_bound(starts.begin(), starts.end(), row.address);
        if (next != starts.end() && *next < row.address + kJmpBytes) continue;
        const uint32_t size = size_of(row.address);
        bool fits = true;
        for (uint32_t k = size; size != 0 && k < kJmpBytes; ++k) fits = fits && is_padding(now[k]);
        if (fits) plan.patched.push_back(row);
    }
    std::sort(plan.on.begin(), plan.on.end(), [](const auto& a, const auto& b) { return a.address < b.address; });
    return plan;
}

bool apply_recompiled(const RecompiledPlan& plan, loader::VaSpan mem, ExecArena& stubs, std::string& err,
                      std::vector<PatchRecord>* log) {
    for (const game::recomp::DispatchEntry& row : plan.patched) {
        uint8_t* p = mem.ptr(row.address, kJmpBytes);
        if (!p) {
            err = "recompiled row at " + symbols::hex8(row.address) + " is outside the image";
            return false;
        }
        uint8_t* stub = stubs.alloc(game::hybrid::kRecompiledStubBytes);
        game::hybrid::write_recompiled_stub(stub, row.address);
        flush_icache(stub, game::hybrid::kRecompiledStubBytes);
        const auto jmp = encode_rel32(kOpJmpRel32, uintptr_t(p), uintptr_t(stub));
        if (log) log->push_back({row.address, std::vector<uint8_t>(p, p + jmp.size())});
        write_with_nops(p, jmp, jmp.size());
        flush_icache(p, jmp.size());
    }
    return true;
}

}  // namespace host::patch
