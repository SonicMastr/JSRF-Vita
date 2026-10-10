#include "symbols/symbol_db.h"

#include <algorithm>
#include <cstdio>
#include <initializer_list>

#include "symbols/csv.h"

namespace host::symbols {
namespace {

// Loads `file` from dir and resolves the named columns into `idx` (same order as `cols`).
bool open_table(const std::filesystem::path& dir, const char* file, std::initializer_list<const char*> cols,
                CsvTable& t, std::vector<int>& idx, std::string& err) {
    if (!load_csv(dir / file, t, err)) {
        err = std::string(file) + ": " + err;
        return false;
    }
    idx.clear();
    for (const char* c : cols) {
        const int i = t.col(c);
        if (i < 0) {
            err = std::string(file) + ": missing column " + c;
            return false;
        }
        idx.push_back(i);
    }
    return true;
}

// Parses one numeric cell; names the file in the error so a bad row is easy to find.
bool u32_field(const std::string& s, uint32_t& v, const char* file, std::string& err) {
    const auto p = parse_u32(s);
    if (!p) {
        err = std::string(file) + ": bad number '" + s + "'";
        return false;
    }
    v = *p;
    return true;
}

}  // namespace

bool SymbolDb::load(const std::filesystem::path& dir, std::string& err) {
    functions_.clear();
    xdk_.clear();
    fs_.clear();
    kernel_.clear();
    game_patches_.clear();
    CsvTable t;
    std::vector<int> c;

    if (!open_table(dir, "functions.csv", {"address", "size", "name", "section", "origin"}, t, c, err)) return false;
    for (const auto& r : t.rows) {
        FunctionSym f;
        if (!u32_field(r[c[0]], f.address, "functions.csv", err) || !u32_field(r[c[1]], f.size, "functions.csv", err))
            return false;
        f.name = r[c[2]];
        f.section = r[c[3]];
        f.origin = r[c[4]];
        functions_.push_back(std::move(f));
    }
    // The export is already address-sorted, but function_containing() relies on it, so do not trust the file.
    std::sort(functions_.begin(), functions_.end(), [](auto& a, auto& b) { return a.address < b.address; });

    if (!open_table(dir, "xdk.csv", {"address", "name", "library", "callconv", "redirect", "prologue"}, t, c, err))
        return false;
    for (const auto& r : t.rows) {
        XdkSym x;
        if (!u32_field(r[c[0]], x.address, "xdk.csv", err)) return false;
        x.name = r[c[1]];
        x.library = r[c[2]];
        x.callconv = r[c[3]];
        x.redirect = r[c[4]] == "yes";
        if (!parse_hex_bytes(r[c[5]], x.prologue)) {
            err = "xdk.csv: bad prologue at " + r[c[0]];
            return false;
        }
        xdk_.push_back(std::move(x));
    }

    if (!open_table(dir, "fs_accesses.csv",
                    {"address", "length", "bytes", "fs_offset", "function_address", "function", "class"}, t, c, err))
        return false;
    for (const auto& r : t.rows) {
        FsAccess a;
        if (!u32_field(r[c[0]], a.address, "fs_accesses.csv", err) ||
            !u32_field(r[c[1]], a.length, "fs_accesses.csv", err))
            return false;
        if (!parse_hex_bytes(r[c[2]], a.bytes)) {
            err = "fs_accesses.csv: bad bytes at " + r[c[0]];
            return false;
        }
        // Empty fs_offset (class "dynamic") and empty function_address (site outside any function) are
        // legal; they keep the defaults -1 and 0.
        if (!r[c[3]].empty()) {
            uint32_t off = 0;
            if (!u32_field(r[c[3]], off, "fs_accesses.csv", err)) return false;
            a.fs_offset = off;
        }
        if (!r[c[4]].empty() && !u32_field(r[c[4]], a.function_address, "fs_accesses.csv", err)) return false;
        a.function = r[c[5]];
        a.cls = r[c[6]];
        // apply_fs_rewrites treats every class other than tib and dynamic as kpcr, so a typo here would
        // silently turn into a rewrite. Reject anything but the three classes the exporter writes.
        if (a.cls != "tib" && a.cls != "kpcr" && a.cls != "dynamic") {
            err = "fs_accesses.csv: unknown class '" + a.cls + "' at " + r[c[0]] +
                  " (expected tib, kpcr or dynamic)";
            return false;
        }
        fs_.push_back(std::move(a));
    }

    if (!open_table(dir, "kernel_imports.csv", {"slot", "thunk_address", "ordinal", "name"}, t, c, err)) return false;
    for (const auto& r : t.rows) {
        KernelImport k;
        if (!u32_field(r[c[0]], k.slot, "kernel_imports.csv", err) ||
            !u32_field(r[c[1]], k.thunk_address, "kernel_imports.csv", err) ||
            !u32_field(r[c[2]], k.ordinal, "kernel_imports.csv", err))
            return false;
        k.name = r[c[3]];
        kernel_.push_back(std::move(k));
    }

    // game_patches.csv is optional: only deterministic mode needs it (boot refuses --deterministic without its rows).
    if (std::filesystem::exists(dir / "game_patches.csv")) {
        if (!open_table(dir, "game_patches.csv", {"address", "name", "bytes", "reason"}, t, c, err)) return false;
        for (const auto& r : t.rows) {
            GamePatchSym g;
            if (!u32_field(r[c[0]], g.address, "game_patches.csv", err)) return false;
            g.name = r[c[1]];
            if (!parse_hex_bytes(r[c[2]], g.bytes)) {
                err = "game_patches.csv: bad bytes for " + g.name;
                return false;
            }
            g.reason = r[c[3]];
            game_patches_.push_back(std::move(g));
        }
    }
    return true;
}

void SymbolDb::add_function(FunctionSym f) {
    // upper_bound keeps the vector sorted: insert after every function whose address is <= f.address.
    auto it = std::upper_bound(functions_.begin(), functions_.end(), f.address,
                               [](uint32_t a, const FunctionSym& s) { return a < s.address; });
    functions_.insert(it, std::move(f));
}

const FunctionSym* SymbolDb::function_containing(uint32_t addr) const {
    // upper_bound finds the first function starting after addr; the one before it is the only candidate
    // that can contain addr. 64-bit sum so address + size cannot wrap.
    auto it = std::upper_bound(functions_.begin(), functions_.end(), addr,
                               [](uint32_t a, const FunctionSym& s) { return a < s.address; });
    if (it == functions_.begin()) return nullptr;
    --it;
    return (uint64_t(addr) < uint64_t(it->address) + it->size) ? &*it : nullptr;
}

std::string SymbolDb::describe(uint32_t addr) const {
    const FunctionSym* f = function_containing(addr);
    if (!f) return hex8(addr);
    if (addr == f->address) return f->name;
    char off[16];
    std::snprintf(off, sizeof off, "+0x%X", addr - f->address);
    return f->name + off;
}

}  // namespace host::symbols
