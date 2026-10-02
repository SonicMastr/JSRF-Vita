#include "patch/redirect.h"

#include <cstring>

#include "patch/fs_rewrite.h"
#include "patch/x86.h"
#include "symbols/csv.h"

namespace host::patch {
namespace {

std::string hex_bytes(const uint8_t* p, size_t n) {
    static const char* d = "0123456789ABCDEF";
    std::string s;
    for (size_t i = 0; i < n; ++i) {
        s.push_back(d[p[i] >> 4]);
        s.push_back(d[p[i] & 15]);
    }
    return s;
}

// A JMP rel32 is 5 bytes, so the recorded prologue must cover at least that much: the jump may only
// overwrite bytes the symbol table has verified.
constexpr size_t kJmpRel32Length = 5;

}  // namespace

bool apply_fs_rewrites(const std::vector<symbols::FsAccess>& sites, const std::set<uint32_t>& patched,
                       loader::VaSpan mem, ExecArena& arena, uint32_t tls_slot, size_t& rewritten, std::string& err,
                       std::vector<PatchRecord>* log) {
    rewritten = 0;
    std::string dynamic;
    for (const auto& s : sites) {
        // tib sites (fs:[0], the SEH exception chain, which sits at the same offset in the Xbox KPCR and the
        // Windows TEB) need no rewrite. Sites inside patched functions disappear behind the JMP that apply_xdk_plan
        // writes, so rewriting them would just clobber bytes that pass owns. Natively-run XAPI functions are not in
        // `patched`, so their sites are rewritten (spec M2 §3.3).
        // function_address 0 (site outside any function) is never in `patched`.
        if (s.cls == "tib" || patched.count(s.function_address)) continue;
        if (s.cls == "dynamic") {
            // fs:[reg+disp] cannot be rewritten statically. Collect them all so the error lists every one.
            dynamic += " " + symbols::hex8(s.address);
            continue;
        }
        uint8_t* p = mem.ptr(s.address, s.length);
        if (!p) {
            err = "fs: site " + symbols::hex8(s.address) + " is outside the mapped image";
            return false;
        }
        // The CSV records the original instruction bytes; a mismatch means a stale export or a
        // double application, and rewriting blindly would corrupt code.
        if (s.bytes.size() != s.length || std::memcmp(p, s.bytes.data(), s.length) != 0) {
            err = "fs: site " + symbols::hex8(s.address) + " bytes mismatch: expected " +
                  hex_bytes(s.bytes.data(), s.bytes.size()) + ", found " + hex_bytes(p, s.length);
            return false;
        }
        if (!rewrite_fs_site(p, s.length, arena, tls_slot, err)) return false;
        // The bytes were verified equal to s.bytes above, so the CSV copy is the original instruction.
        if (log) log->push_back({s.address, s.bytes});
        ++rewritten;
    }
    if (!dynamic.empty()) {
        err = "register-relative (dynamic) fs: accesses outside patched functions:" + dynamic;
        return false;
    }
    return true;
}

bool apply_xdk_plan(const std::vector<XdkDecision>& plan, const Registry& registry, loader::VaSpan mem,
                    TrapTable& traps, XdkCounts& counts, std::string& err, std::vector<PatchRecord>* log) {
    counts = {};
    for (const XdkDecision& d : plan) {
        const symbols::XdkSym& x = *d.sym;
        if (d.outcome == XdkOutcome::Untouched) continue;
        if (d.outcome == XdkOutcome::Native) {
            ++counts.native;
            continue;
        }
        uint8_t* p = mem.ptr(x.address, uint32_t(x.prologue.size()));
        if (!p || x.prologue.size() < kJmpRel32Length) {
            err = "XDK function " + x.name + " at " + symbols::hex8(x.address) + " cannot be patched";
            return false;
        }
        // Also what rejects a second application: the entry then starts with E9, not the prologue.
        if (std::memcmp(p, x.prologue.data(), x.prologue.size()) != 0) {
            err = "prologue mismatch at " + symbols::hex8(x.address) + " (" + x.name + "): expected " +
                  hex_bytes(x.prologue.data(), x.prologue.size()) + ", found " + hex_bytes(p, x.prologue.size());
            return false;
        }
        uint32_t target = 0;
        if (d.outcome == XdkOutcome::Registered) {
            const Replacement* r = registry.xdk(x.name);
            if (!r) {
                err = "plan and registry disagree: no replacement for XDK function " + x.name;
                return false;
            }
            if (x.callconv != callconv_name(r->conv)) {
                err = "XDK function " + x.name + ": xdk.csv callconv is '" + x.callconv + "' but the registry entry is " +
                      callconv_name(r->conv) +
                      "; check the convention in Ghidra, set it on the function and re-export symbols/";
                return false;
            }
            target = r->target;
            ++counts.registered;
        } else {
            target = traps.make_stub({TrapKind::Xdk, x.name, x.address});
            ++counts.trapped;
        }
        // `jmp target` rather than `call`: the caller's return address and stack arguments stay exactly as the
        // original function would have seen them (see TrapHandler's "called from" in trap.h).
        const auto jmp = encode_rel32(kOpJmpRel32, uintptr_t(p), target);
        // Only the JMP's 5 bytes are overwritten, so only those need backing up (the prologue was just verified).
        if (log) log->push_back({x.address, std::vector<uint8_t>(p, p + jmp.size())});
        write_with_nops(p, jmp, jmp.size());
        flush_icache(p, jmp.size());
    }
    return true;
}

}  // namespace host::patch
