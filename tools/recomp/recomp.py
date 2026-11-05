#!/usr/bin/env python3
"""The static recompiler (spec M13): translates the XBE's functions (the game's, the CRT's and the XDK's) into portable
C++ over the runtime in game/include/game/recomp/.

usage: recomp.py --xbe <default.xbe> [--symbols <dir>] --out <dir> [--shards N] [--only <hex>,...] [--overrides <file>]
                 [--origins game,crt,xdk]   which functions.csv origins to translate (default: all three)
                 [--hot-list <file>]        functions to place first (spec M18-D6: hex addresses, `#` comments)
       recomp.py --fixtures <fixtures.py> --out <dir>

Writes into <out> (never into the repository: the output is a translation of the game's code, AGENTS rule 3):
  recomp_generated.h       declarations, the JSRF_RC_* call macros, the format stamp (TRANSLATION_FORMAT below)
  recomp_NN.cpp            the functions, in N shards by address
  recomp_dispatch.cpp      every entry point and its function, sorted by address, for indirect calls
  recomp_manifest.txt      what was translated, what fell back to a dynamic x87 stack, what could not be translated,
                           and the coverage report (coverage.py): every table jump with its rows and how they were
                           bounded, every data reference to code with what lies there, every call table, function
                           pointer and routine handed to a registrar, and each `missing` target
Exits 1 when a function cannot be translated (they are listed; one the translator found itself, spec M14-D12, is only
listed in the manifest) or when a target the game reaches through data has no translation (the `missing` lines: a
table jump's case, a vtable's or call table's row, a function pointer's value, a registered routine), 2 on a usage
error.
"""
import hashlib
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

import coverage              # noqa: E402
import emit as em            # noqa: E402
import flow as fl            # noqa: E402
import gaps                  # noqa: E402
from image import Function, Image, Program   # noqa: E402

# The format of what this recompiler writes, stamped into recomp_generated.h as JSRF_RECOMP_FORMAT. A build of a
# translation written earlier (JSRF_RECOMP_DIR: the WSL and Vita builds) refuses one whose stamp is missing or differs
# (tools/recomp/format.cmake, from game/CMakeLists.txt): an older translation still compiles, but can lack what the
# runtime now relies on, such as the loop barriers of spec M16-D9, without which a call-free spin never ends. Raise
# it with any change to what the translator writes for the XBE. format.cmake reads this line, so keep its shape.
TRANSLATION_FORMAT = 11

HEADER = """{banner}
#pragma once
// The recompiler's output format (tools/recomp/recomp.py TRANSLATION_FORMAT), which tools/recomp/format.cmake checks.
#define JSRF_RECOMP_FORMAT {format}
#include <cmath>
#include <cstdint>

#include "game/convert.h"
#include "game/float4.h"
#include "game/recomp/cpu.h"
#include "game/recomp/ops.h"
#include "game/recomp/runtime.h"

namespace game::recomp::{space} {{
using namespace ::game::recomp;

{declarations}

void register_translation();

// How each translated function reaches guest memory (game/recomp/cpu.h, spec M16-D9): through the global base and
// the write hook on the hybrid host and in the tests, which observe writes; directly from one base held in a register
// in a native build, which never installs a hook.
#if defined(JSRF_RECOMP_DIRECT_MEMORY)
using Memory = ::game::recomp::DirectMemory;
#else
using Memory = ::game::recomp::TrackedMemory;
#endif
// A function that names an address in the D3D shadow region tells the runtime of each store into it (spec M26-D6).
using ShadowMemory = ::game::recomp::ShadowAccess<Memory>;

#if defined(JSRF_RECOMP_HYBRID)
// The hybrid host (spec M13-D11): every call goes to whatever is at the address now (the original, a decompiled row,
// a library replacement, or another recompiled row), through a real x86 call.
#define JSRF_RC_CALL(target, fn, ret) ::game::recomp::call_guest(c, target, ret)
#define JSRF_RC_CALL_EXTERNAL(target, ret) ::game::recomp::call_guest(c, target, ret)
#define JSRF_RC_CALL_INDIRECT(target, ret) ::game::recomp::call_guest(c, target, ret)
#define JSRF_RC_TAIL(target, fn) ::game::recomp::tail_guest(c, target)
#define JSRF_RC_TAIL_EXTERNAL(target) ::game::recomp::tail_guest(c, target)
#define JSRF_RC_TAIL_INDIRECT(target) ::game::recomp::tail_guest(c, target)
#else
// A native build (spec M13-D7): the return address goes on the guest stack as the original pushes it, and the callee
// is a C++ function, reached through its slot so that an override the host installed runs in its place (spec
// M14-D11); an external target goes through the runtime. An indirect target is read before the return address is
// pushed, as CALL reads its operand (the push may overwrite the dword it names), and its slot is found through the
// indirect-call table at the call site (game/recomp/runtime.h call_indirect_at_site, spec M18-D7).
#define JSRF_RC_CALL(target, fn, ret) do {{ c.esp -= 4; mem.store32(c.esp, ret); fn##_slot(c); }} while (0)
#define JSRF_RC_CALL_EXTERNAL(target, ret) do {{ c.esp -= 4; mem.store32(c.esp, ret); call_external(c, target); }} while (0)
#define JSRF_RC_CALL_INDIRECT(target, ret) do {{ const uint32_t jsrf_rc_target = (target); c.esp -= 4; mem.store32(c.esp, ret); call_indirect_at_site(c, jsrf_rc_target); }} while (0)
#define JSRF_RC_TAIL(target, fn) fn##_slot(c)
#define JSRF_RC_TAIL_EXTERNAL(target) call_external(c, target)
#define JSRF_RC_TAIL_INDIRECT(target) call_indirect_at_site(c, target)
#endif

}}  // namespace game::recomp::{space}
"""

SHARD = """{banner}
#include "recomp_generated.h"

namespace game::recomp::{space} {{

{functions}
}}  // namespace game::recomp::{space}
"""

DISPATCH = """{banner}
#include "recomp_generated.h"

namespace game::recomp::{space} {{

// Each entry's slot: what a native build's calls of it run, the translation unless the host installed an override
// (game/recomp/runtime.h set_override, spec M14-D11).
{slots}

// Flags: 1 a function start, 2 reached only by CALL (game/recomp/runtime.h). Then the bytes the function's RET pops
// besides the return address (0xFFFFFFFF: it has no RET of its own), and the bytes of code decoded from the entry with
// no gap, inside which the hybrid host patches no other entry.
const DispatchEntry kDispatch[] = {{
{entries}
}};

// Makes the translation's entry points known to call_indirect (spec M13-D7). The host calls it once at start.
void register_translation() {{
    set_dispatch(kDispatch, sizeof kDispatch / sizeof kDispatch[0], "{source}");
}}

}}  // namespace game::recomp::{space}
"""


# The first line of every file written, and the namespace: the XBE's translation is the user's game and is never
# committed; the fixtures' translation is of test programs and is (tests/recomp/generated/), in its own namespace so
# a program may link both.
XBE_BANNER = ("// Generated by tools/recomp/recomp.py from the user's own XBE (spec M13). Never commit this file "
              "(AGENTS rule 3).")
FIXTURE_BANNER = ("// Generated by tools/recomp/recomp.py --fixtures from tests/recomp/fixtures.py: test programs, not game "
                  "code. Regenerate, never edit.")
XBE_NAMESPACE = "generated"
FIXTURE_NAMESPACE = "fixtures"


class Translation:
    """What every function's translation needs to know about the others."""

    def __init__(self, image, program, functions, overrides=(), discover_origins=None):
        """`discover_origins`: find the functions Ghidra never disassembled (gaps.py, spec M14-D12) and translate
        those of these origins; None finds none."""
        self.image = image
        self.program = program
        self.decoder = fl.Decoder(image)
        self.overrides = set(overrides)
        self.functions = set(functions) - self.overrides
        self.entries = set(program.entries()) | self.functions
        self.flows = {}
        self.float_returners = set()
        self.failures = {}
        self.indirect_floats = {}
        self.jumped_into = set()
        self.discover_origins = discover_origins
        self.found = {}          # entry -> gaps.Found
        self.table_targets = set()   # jump-table rows outside their function that became entries (add_table_targets)
        # Known starts a found function claimed (gaps.discover): {start: (found function, its instruction over it)}.
        self.claimed = {}
        # Entries that lie inside another function's instruction (demote_overlapped_starts): {entry: (function,
        # instruction)}.
        self.demoted = {}

    def entry_flags_of(self, address):
        """kEntryFunctionStart (1) for an address that starts a function, kEntryCallOnly (2) when, besides, no code
        jumps or falls into it (game/recomp/runtime.h, spec M13-D11). A function the translator found itself (spec
        M14-D12) is never call-only: the hybrid host patches only what Ghidra's evidence backs, since a false positive
        could be data the game reads. A start inside another function's instruction is neither (self.demoted)."""
        if address in self.demoted:
            return 0
        fn = self.program.functions.get(address)
        start = fn is not None
        call_only = start and address not in self.jumped_into and address not in self.found
        if call_only and fn.size < 5:
            # A JMP over a short function runs into the bytes after it, which must be padding (INT3, NOP).
            tail = self.image.read(address + fn.size, 5 - fn.size)
            call_only = all(b in (0xCC, 0x90) for b in tail)
        return (1 if start else 0) | (2 if call_only else 0)

    def ret_bytes_of(self, address):
        """The bytes the function's RET pops besides the return address (its RET n), or 0xFFFFFFFF when it has no RET
        of its own (it ends in tail calls): what a host checks an override of it against (spec M14-D11)."""
        f = self.flows.get(address)
        return f.ret_pop if f is not None and f.ret_pop is not None else 0xFFFFFFFF

    def code_bytes_of(self, address):
        """The bytes of code the translation decoded from `address` with no gap (game/recomp/runtime.h
        DispatchEntry::code_bytes): the hybrid host patches no other entry inside them."""
        f = self.flows.get(address)
        end = address
        while f is not None and end in f.insns:
            end += f.insns[end].size
        return end - address

    def demote_overlapped_starts(self):
        """Finds each entry that lies strictly inside an instruction of another function's translation (Ghidra made
        FUN_00100000 from the constant in `test eax, 0x100000` at 0x0001350E, and it lies inside 0x000FFFD0's MOVZX at
        0x000FFFFF). x86 code never calls such an address as a function, and a JMP patched there would cut into the
        other function's instruction, so it is demoted: neither a function start nor call-only (entry_flags_of). It
        keeps its translation, which runs those bytes as x86 code reaching it would."""
        entries = set(self.flows)
        for owner, f in self.flows.items():
            for a, insn in f.insns.items():
                for inside in range(a + 1, a + insn.size):
                    if inside in entries and inside != owner and inside not in self.demoted:
                        self.demoted[inside] = (owner, a)

    def callee_name(self, target):
        return f"f_{target:08X}" if target in self.functions and target not in self.failures else None

    def build_flows(self):
        self.build_function_flows(sorted(self.functions))
        if self.discover_origins is not None:
            self.add_found_functions()
        self.add_table_targets()
        self.demote_overlapped_starts()
        self.analyse_flows()

    def build_function_flows(self, addresses):
        for a in addresses:
            fn = self.program.functions.get(a)
            extent = (a, a + fn.size) if fn is not None and fn.size > 0 else None
            try:
                self.flows[a] = fl.build(a, self.decoder, self.program, stop_at=self.entries, extent=extent)
                self.failures.pop(a, None)
            except (fl.TranslationError, em.Untranslatable) as error:
                self.flows.pop(a, None)
                self.failures[a] = str(error)

    def add_table_targets(self):
        """Makes each jump-table row that lies outside its function and starts no known function an entry of its own
        (flow.Switch.outside, tables.py), as calls.csv's `inside` targets are: the table jump tail-calls it. x86 code
        reaches it by a jump, so it is neither a function start nor call-only, and the hybrid host never patches it.
        The flows that decoded through it stop there now, so they are decoded again, until no new row turns up."""
        # A table jump with no bound check takes the rows that are known functions' starts (tables.unbounded_rows),
        # and discovery has found more of those since the known functions were decoded (0x00100770's 0x00100AB0).
        if self.found:
            self.build_function_flows(sorted(a for a, f in self.flows.items()
                                             if any(not sw.bounded for sw in f.switches.values())))
        while True:
            rows = {t for f in self.flows.values() for sw in f.switches.values() for t in sw.outside}
            new = sorted(rows - self.entries)
            if not new:
                return
            self.table_targets.update(new)
            self.functions.update(new)
            self.entries.update(new)
            stopped = [a for a, f in self.flows.items() if any(t in f.insns for t in new)]
            self.build_function_flows(sorted(set(stopped) | set(new)))

    def add_found_functions(self):
        """Adds the functions gaps.py finds from the known functions' pointers (spec M14-D12). None lies in code a known
        function's flow reaches, so those flows stay as they are; one may run over a known start that lies inside its
        instruction (self.claimed), which demote_overlapped_starts then demotes."""
        code_immediates = [x for f in self.flows.values() for x in gaps.immediates(f)]
        code_of = {a: set(f.insns) for a, f in self.flows.items()}
        known_code = set().union(*code_of.values()) if code_of else set()
        known_data = [(sw.start, sw.end) for f in self.flows.values() for sw in f.switches.values()]
        self.found = gaps.discover(self.image, self.program, self.decoder, code_immediates, known_code, known_data,
                                   code_of=code_of, claimed=self.claimed)
        added = []
        for a, f in sorted(self.found.items()):
            self.program.functions[a] = Function(a, f.size, f.origin, f"sub_{a:08X}", f.section)
            if f.origin in self.discover_origins and a not in self.overrides:
                self.functions.add(a)
                added.append(a)
        self.entries |= set(self.found)
        self.build_function_flows(added)

    def analyse_flows(self):
        # Flag liveness is a fixpoint over the call graph: a function entered with live flags makes them live at
        # every jump and call into it (spec M13-D4).
        changed = True
        while changed:
            changed = False
            for a, f in self.flows.items():
                before = f.flags_in
                fl.analyse_flags(f, self.entry_flags)
                if f.flags_in != before:
                    changed = True
        # Every entry some code jumps or falls into (a tail call, a fall-through into the next function, a switch
        # case in another function): x86 code may reach it with something other than a return address at ESP.
        self.jumped_into = set()
        for f in self.flows.values():
            self.jumped_into.update(f.tail_calls.values())
            for sw in f.switches.values():
                self.jumped_into.update(sw.outside)
        # The premise that lets a call define every flag: none is read after one before it is set again (M13-D4).
        for a, f in self.flows.items():
            for site, insn in f.insns.items():
                if insn.mnemonic == "call" and f.flags_live_after.get(site) and a not in self.failures:
                    flags = ", ".join(sorted(f.flags_live_after[site]))
                    self.failures[a] = f"flags ({flags}) live after the call at 0x{site:08X}"

    def fatal_failures(self):
        """The failures that fail the run: a found function's (spec M14-D12) is only listed, since its evidence is
        weaker than Ghidra's, and a native run that reaches one stops there, naming it."""
        return {a: why for a, why in self.failures.items() if a not in self.found}

    def entry_flags(self, target):
        f = self.flows.get(target)
        return f.flags_in if f is not None else frozenset()

    def summarise_x87(self):
        """Float returns are a fixpoint over the call graph: a function returns a float when a RET leaves one on the
        stack, or it ends in a tail call of a function that does."""
        changed = True
        rounds = 0
        while changed and rounds < 20:
            changed = False
            rounds += 1
            for a, f in self.flows.items():
                fl.analyse_x87(f, self.float_returners, lambda site, f=f: fl.indirect_float_guess(f, site))
                returns = f.returns_float == 1 or any(t in self.float_returners for t in f.tail_calls.values())
                if returns and a not in self.float_returners:
                    self.float_returners.add(a)
                    changed = True

    def emit_all(self):
        out = {}
        for a, f in sorted(self.flows.items()):
            if a in self.failures:
                continue
            try:
                out[a] = em.FunctionEmitter(f, self).emit(f"f_{a:08X}")
            except em.Untranslatable as error:
                self.failures[a] = str(error)
        return out


# Spec M19-D4 (the D2 amendment): addresses inside game functions that are entries of their own, so that the host can
# override the code from there on. Code that falls or jumps into an entry tail-calls it through its slot (spec M13-D7),
# so without an override the split translation runs the same instructions in the same order. Each is an instruction
# boundary that no later code of its function jumps back over (disassembly, 2026-10-20).
SPLIT_ENTRIES = {
    0x00013B24: "the turn 0x00013A80 after UPD (CALL 0x000123E0 at 0x00013B1F): MID, DRAW, POST, Present, pacing",
    0x00013F1C: "the turn's Present decision: CMP [ESI+0x74],EBX; POP EDI; JNE 0x00013F5C; CALL [wrapper+0xB8]",
    0x00013F5C: "the turn's end: game+0x87E0 and +0x87E4 incremented; POP ESI; POP EBP; POP EBX; RET",
}


def secondary_entries(program):
    """Targets of calls and jumps that land inside a function rather than at its entry (calls.csv's `inside` rows):
    each becomes a function of its own (spec M13-D7)."""
    import csv
    out = set()
    calls = Path(program_dir(program)) / "calls.csv"
    for row in csv.DictReader(calls.read_text(encoding="utf-8").splitlines()):
        if row["kind"] in ("call", "tail") and row["detail"] == "inside" and row["target"]:
            out.add(int(row["target"], 16))
    return out


def program_dir(program):
    return program.symbols_dir


def write_outputs(out_dir, translation, bodies, shards, banner=XBE_BANNER, space=XBE_NAMESPACE, source="", hot=frozenset()):
    out_dir = Path(out_dir)
    out_dir.mkdir(parents=True, exist_ok=True)
    names = sorted(bodies)
    # Spec M18-D6's function ordering: a function a profile found hot is written as JSRF_RC_HOT (game/recomp/cpu.h: a
    # .text.hot.* section on an ELF target, which the default linker script places ahead of the rest of .text), so the
    # hot code lies together. The Razor capture of the Dogenzaka stage put 22.6% of the translation's samples on the
    # first instructions of functions, the code it ran (1.07 MiB) spread over 5.4 MiB of text.
    placed = {a for a in hot if a in bodies}
    bodies = {a: ("JSRF_RC_HOT " + b if a in placed and b.startswith("void ") else b) for a, b in bodies.items()}
    decls = "\n".join(f"void f_{a:08X}(Cpu& c);\nextern Function f_{a:08X}_slot;" for a in names)
    (out_dir / "recomp_generated.h").write_text(HEADER.format(banner=banner, format=TRANSLATION_FORMAT, space=space,
                                                                    declarations=decls), encoding="utf-8", newline="\n")
    buckets = [[] for _ in range(shards)]
    for i, a in enumerate(names):
        buckets[i * shards // max(1, len(names))].append(bodies[a])
    for i, bucket in enumerate(buckets):
        (out_dir / f"recomp_{i:02d}.cpp").write_text(SHARD.format(banner=banner, space=space, functions="\n".join(bucket)), encoding="utf-8",
                                                     newline="\n")
    slots = "\n".join(f"Function f_{a:08X}_slot = f_{a:08X};" for a in names)
    entries = "\n".join(f"    {{0x{a:08X}u, f_{a:08X}, {translation.entry_flags_of(a)}u, &f_{a:08X}_slot, "
                        f"{translation.ret_bytes_of(a)}u, {translation.code_bytes_of(a)}u}},"
                        for a in names) or "    {0u, nullptr, 0u, nullptr, 0u, 0u},"
    (out_dir / "recomp_dispatch.cpp").write_text(DISPATCH.format(banner=banner, space=space, slots=slots, entries=entries,
                                                                 source=source), encoding="utf-8", newline="\n")
    dynamic = sorted(a for a, f in translation.flows.items() if not f.x87_static and a in bodies)
    lines = [f"translated {len(bodies)} functions; {len(dynamic)} with a dynamic x87 stack; "
             f"{len(translation.failures)} not translated", ""]
    if hot:
        lines += [f"hot: {len(placed)} functions placed first ({len(hot)} listed)", ""]
    lines += [f"dynamic-x87 0x{a:08X}: {translation.flows[a].x87_reason}" for a in dynamic]
    lines += [f"failed 0x{a:08X}: {why}" for a, why in sorted(translation.failures.items())]
    lines += [f"found 0x{a:08X} size {f.size} origin {f.origin} {f.evidence}" for a, f in sorted(translation.found.items())]
    lines += [f"claimed 0x{a:08X}: the found function 0x{owner:08X}'s instruction at 0x{at:08X} runs over it"
              for a, (owner, at) in sorted(translation.claimed.items())]
    lines += [f"demoted 0x{a:08X}: inside the instruction at 0x{at:08X} of 0x{owner:08X}"
              for a, (owner, at) in sorted(translation.demoted.items())]
    report = coverage.check(translation)
    lines += [""] + report.lines
    lines += [f"missing 0x{a:08X}: {why}" for a, why in report.missing]
    (out_dir / "recomp_manifest.txt").write_text("\n".join(lines) + "\n", encoding="utf-8", newline="\n")
    return report


def main(argv):
    args = list(argv)
    xbe = symbols = out = only = fixtures = overrides_file = hot_file = None
    shards = 32
    origins = {"game", "crt", "xdk"}
    try:
        while args:
            flag = args.pop(0)
            if flag == "--xbe":
                xbe = args.pop(0)
            elif flag == "--symbols":
                symbols = args.pop(0)
            elif flag == "--out":
                out = args.pop(0)
            elif flag == "--shards":
                shards = int(args.pop(0))
            elif flag == "--only":
                only = {int(x, 16) for x in args.pop(0).split(",")}
            elif flag == "--fixtures":
                fixtures = args.pop(0)
            elif flag == "--overrides":
                overrides_file = args.pop(0)
            elif flag == "--origins":
                origins = set(args.pop(0).split(","))
            elif flag == "--hot-list":
                hot_file = args.pop(0)
            else:
                raise ValueError(flag)
        if out is None or (xbe is None and fixtures is None):
            raise ValueError("missing --out, or --xbe/--fixtures")
    except (IndexError, ValueError) as error:
        usage = [line for line in __doc__.splitlines() if line.startswith("usage:")]
        print(f"recomp.py: {error}\n" + usage[0], file=sys.stderr)
        return 2

    if fixtures:
        import fixtures as fx
        image, program, functions = fx.load(fixtures)
    else:
        repo = Path(__file__).resolve().parents[2]
        symbols = Path(symbols or repo / "symbols")
        image = Image(xbe)
        program = Program(symbols)
        program.symbols_dir = symbols
        functions = {a for a, fn in program.functions.items() if fn.origin in origins}
        functions |= secondary_entries(program) | set(SPLIT_ENTRIES)
        if only:
            functions &= only
    hot = frozenset()
    if hot_file:
        # One hex address per line (or several, whitespace-separated); `#` starts a comment.
        text = " ".join(line.split("#", 1)[0] for line in Path(hot_file).read_text(encoding="utf-8").splitlines())
        hot = frozenset(int(x, 16) for x in text.split())
    overrides = set()
    if overrides_file:
        overrides = {int(x, 16) for x in Path(overrides_file).read_text(encoding="utf-8").split()}
    # Code Ghidra never disassembled is found from the XBE itself (spec M14-D12); a test run of chosen functions
    # (--only) and the fixtures take only what they list.
    discover_origins = origins if not fixtures and not only else None
    t = Translation(image, program, functions, overrides, discover_origins)
    t.build_flows()
    t.summarise_x87()
    bodies = t.emit_all()
    if fixtures:
        report = write_outputs(out, t, bodies, shards, FIXTURE_BANNER, FIXTURE_NAMESPACE)
    else:
        # The host refuses a translation of another XBE than the one it loads (spec M13-D11).
        report = write_outputs(out, t, bodies, shards, source=hashlib.sha1(Path(xbe).read_bytes()).hexdigest(), hot=hot)
    print(f"recomp: {len(bodies)} functions translated ({len(t.found)} found outside Ghidra's), {len(t.failures)} not, "
          f"{sum(1 for f in t.flows.values() if not f.x87_static)} with a dynamic x87 stack")
    for line in report.lines:
        if line.startswith("coverage: "):
            print(f"recomp: {line}")
    fatal = t.fatal_failures()
    for a, why in sorted(fatal.items())[:40]:
        print(f"  0x{a:08X}: {why}", file=sys.stderr)
    # A target the game reaches through data with no translation stops a native run when it gets there (garage free
    # roam reached 0x000FFFD0 through its vtable): the generation fails instead, naming each.
    for a, why in report.missing[:40]:
        print(f"  missing 0x{a:08X}: {why}", file=sys.stderr)
    return 1 if fatal or report.missing else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
