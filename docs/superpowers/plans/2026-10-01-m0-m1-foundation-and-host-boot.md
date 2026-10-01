# M0 + M1: Foundation, Ghidra Exports, and Host Boot to First Trap — Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Stand up the repository and build, export verified symbol data from the Ghidra project into `symbols/`, and build `jsrf.exe`. The host loads JSRF's `default.xbe` at its original addresses, redirects every kernel import and XDK entry point to logging traps, rewrites the KPCR `fs:` accesses, runs the original entry point, and stops at the same first trap on every run.

**Architecture:**
- A Ghidra script (`tools/ghidra/ExportSymbols.java`) writes deterministic CSVs, which are committed under `symbols/`.
- A Windows x86 host, split into two parts:
  - `jsrf_host_core`, a static library tested by `jsrf_tests`,
  - `jsrf.exe`, linked at `/BASE:0x10000 /FIXED` with a `0x278000`-byte reservation array placed at VA `0x11000`.
- The host reads `symbols/*.csv` at runtime, then patches the mapped XBE:
  - trap stubs for kernel imports and redirected XDK functions,
  - `CALL` stubs for `fs:` instructions with non-zero offsets, backed by a per-thread fake KPCR/KTHREAD.

**Tech Stack:**
- C++20 for host and tests, C++17 for `libs/`.
- MSVC v14.5x (Visual Studio 18 Build Tools), CMake 3.29 + Ninja, doctest 2.4.11.
- Ghidra 12.0.3 (Java GhidraScript) and Python 3.14 (validator only).

**Spec:** `docs/superpowers/specs/2026-10-01-jsrf-decomp-architecture-design.md`. Read §4, §6, §12 before starting.

## Global Constraints

- **Repo root:** `C:\Users\jaylo\JSRF Decompilation`. The path contains a space, so always quote it.
- **Game files are never committed:** `*.xbe`, `*.iso`, `*.xiso`, media, user data. `symbols/` holds only addresses, names, sizes and short instruction bytes.
- **Line endings:** every text file in git is LF, except `*.ps1`/`*.bat`/`*.cmd` (CRLF). `symbols/*.csv` must be byte-identical across exports.
- **Languages:** `libs/` is C++17 (`cxx_std_17`). `host/` and `tests/` are C++20 (`cxx_std_20`).
- **Build platforms:** host and host tests build only when `WIN32 AND CMAKE_SIZEOF_VOID_P EQUAL 4`. The `win-x64-debug` preset builds `libs/` and the tests that don't need the host.
- **Build commands:** every build goes through `scripts/build.ps1`, which enters the VS developer shell for the right architecture. Never run `cmake` in a plain shell.
- **`jsrf.exe` link flags:** `/BASE:0x10000 /FIXED /DYNAMICBASE:NO /LARGEADDRESSAWARE /SAFESEH:NO /INCREMENTAL:NO /SECTION:.text,ERW`.
- **Verified binary facts (spec §4):**

| Fact | Value |
|---|---|
| base | `0x00010000` |
| entry | `0x00148023` |
| kernel thunk table | `0x001C3F60`, 120 entries |
| TLS directory | `0x001E0C2C` (raw 0, zero-fill `0x0C`, index at `0x00264850`) |
| TLS index | `-5` |
| certificate | title `0x5345000A`, version `1`, region `1` |

- **Trap exit code:** `0x7A`.
- **Commits:** end every commit message with `Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>`. Use `git -c user.email="jaylon@kobo.io" commit ...` if git has no identity configured.
- **Real XBE path:** `C:\Users\jaylo\Desktop\JSRF - Jet Set Radio Future (USA).xiso\default.xbe`. Tests read it from the `JSRF_XBE` env var, which `scripts/build.ps1 -Xbe <path>` sets.

---

## File Structure

```
.gitattributes                         LF policy
CMakeLists.txt                         root: options, doctest target, subdirs, validate_symbols test
CMakePresets.json                      win-x86-debug, win-x86-release, win-x64-debug
scripts/build.ps1                      enters VS dev shell, configure/build/test a preset
external/doctest/                      git submodule (v2.4.11)
tools/ghidra/ExportSymbols.java        the only Ghidra script: writes every symbols/* file
tools/validate_symbols.py              format + spec-fact checks for symbols/*
symbols/functions.csv                  (generated) all functions
symbols/kernel_imports.csv             (generated) decoded thunk table
symbols/fs_accesses.csv                (generated) every fs:-prefixed instruction
symbols/header_refs.csv                (generated) refs into 0x10000-0x10FFF from non-XDK code
symbols/xdk.csv                        (generated) XDK + CRT functions, redirect flags, prologues
symbols/xdk_coverage.md                (generated) coverage + gap report
symbols/redirect_overrides.csv         (hand-written) redirect overrides
symbols/gap_notes.md                   (hand-written) record of gap-filling renames
libs/xkrnl/                            xboxkrnl export table (ordinal → name/kind/callconv)
host/CMakeLists.txt                    jsrf_host_core (static lib) + jsrf (exe)
host/main.cpp                          CLI entry; --check-layout; calls boot()
host/reserve.cpp                       the .text$00xbe reservation array (exe only)
host/boot.h/.cpp                       boot orchestration + production trap handler
host/cli.h/.cpp                        Options + parse_cli + exe_dir
host/log.h/.cpp                        logging
host/util/file.h/.cpp                  read_file / read_text_file
host/xbe/xbe.h/.cpp                    XBE parser
host/symbols/csv.h/.cpp                CSV parser + number/hex helpers
host/symbols/symbol_db.h/.cpp          typed loaders for symbols/*.csv + address lookup
host/patch/x86.h/.cpp                  rel32 encoders, NOP padding
host/patch/exec_arena.h/.cpp           RWX allocator + icache flush
host/patch/trap.h/.cpp                 trap stubs, trap_common, format_trap
host/patch/fs_rewrite.h/.cpp           fs: decoder, stub builder, site rewriter
host/patch/redirect.h/.cpp             apply XDK redirects / fs rewrites over symbol rows
host/runtime/fs_tls.h/.cpp             Windows TLS slot holding the current fake KPCR
host/runtime/xthread.h/.cpp            fake KPCR/KTHREAD/TLS per Xbox thread
host/runtime/crash.h/.cpp              unhandled-exception filter, EBP walk, minidump
host/loader/va_span.h                  VA → pointer view
host/loader/address_space.h/.cpp       layout constants + check_layout
host/loader/loader.h/.cpp              map_sections
host/loader/kernel_thunks.h/.cpp       patch_kernel_thunks
tests/CMakeLists.txt                   jsrf_tests (+ host tests on x86), jsrf_integration_tests
tests/test_main.cpp                    doctest main
tests/test_smoke.cpp                   architecture check
tests/xkrnl/test_exports.cpp
tests/host/xbe_builder.h               synthetic XBE builder for tests
tests/host/test_*.cpp                  one file per host unit
tests/integration/test_m1_boot.cpp     runs jsrf.exe on the real XBE
tests/golden/m1_first_trap.txt         expected first TRAP line
```

---

## Task 1: Repository scaffold and build

**Files:**
- Create: `.gitattributes`, `CMakeLists.txt`, `CMakePresets.json`, `scripts/build.ps1`, `host/CMakeLists.txt`, `host/main.cpp`, `tests/CMakeLists.txt`, `tests/test_main.cpp`, `tests/test_smoke.cpp`
- Submodule: `external/doctest` at tag `v2.4.11`

**Interfaces:**
- Produces:
  - The CMake targets `doctest` (INTERFACE), `jsrf` (x86 only) and `jsrf_tests`.
  - The ctest tests `unit` and `host_runs` (x86 only).
  - The cache variable `JSRF_BUILD_HOST`.
  - `scripts/build.ps1 -Preset <name> [-NoTest] [-Xbe <path>]`.

- [ ] **Step 1: Add `.gitattributes` and renormalize**

`.gitattributes`:
```gitattributes
* text=auto eol=lf
*.ps1 text eol=crlf
*.bat text eol=crlf
*.cmd text eol=crlf
```

Run:
```bash
cd "/c/Users/jaylo/JSRF Decompilation" && git add --renormalize . && git status --short
```
Expected: `.gitattributes` shows as new. The spec and `.gitignore` may show as modified (line endings). That's fine.

- [ ] **Step 2: Add the doctest submodule**

```bash
cd "/c/Users/jaylo/JSRF Decompilation" && git submodule add https://github.com/doctest/doctest.git external/doctest && git -C external/doctest checkout v2.4.11 && ls external/doctest/doctest/doctest.h
```
Expected: the last command prints `external/doctest/doctest/doctest.h`.

- [ ] **Step 3: Write the build script**

`scripts/build.ps1`:
```powershell
# Configures, builds and (unless -NoTest) tests one CMake preset inside the
# Visual Studio developer shell for the preset's architecture.
param(
    [string]$Preset = "win-x86-debug",
    [switch]$NoTest,
    [string]$Xbe = ""
)
$ErrorActionPreference = "Stop"
$repo = Split-Path -Parent $PSScriptRoot
$arch = if ($Preset -like "*x64*") { "x64" } else { "x86" }

$vswhere = Join-Path ${env:ProgramFiles(x86)} "Microsoft Visual Studio\Installer\vswhere.exe"
$vs = & $vswhere -latest -products * -property installationPath
if (-not $vs) { throw "Visual Studio with C++ tools not found (vswhere returned nothing)" }
Import-Module (Join-Path $vs "Common7\Tools\Microsoft.VisualStudio.DevShell.dll")
Enter-VsDevShell -VsInstallPath $vs -SkipAutomaticLocation -DevCmdArguments "-arch=$arch -host_arch=x64" | Out-Null

if ($Xbe) { $env:JSRF_XBE = $Xbe }
Push-Location $repo
try {
    cmake --preset $Preset
    if ($LASTEXITCODE) { exit $LASTEXITCODE }
    cmake --build --preset $Preset
    if ($LASTEXITCODE) { exit $LASTEXITCODE }
    if (-not $NoTest) {
        ctest --preset $Preset
        if ($LASTEXITCODE) { exit $LASTEXITCODE }
    }
} finally {
    Pop-Location
}
```

- [ ] **Step 4: Write `CMakePresets.json`**

```json
{
  "version": 6,
  "cmakeMinimumRequired": { "major": 3, "minor": 28, "patch": 0 },
  "configurePresets": [
    {
      "name": "base",
      "hidden": true,
      "generator": "Ninja",
      "binaryDir": "${sourceDir}/build/${presetName}",
      "cacheVariables": { "CMAKE_C_COMPILER": "cl", "CMAKE_CXX_COMPILER": "cl" }
    },
    { "name": "win-x86-debug", "inherits": "base",
      "cacheVariables": { "CMAKE_BUILD_TYPE": "Debug", "JSRF_EXPECT_ARCH": "x86" } },
    { "name": "win-x86-release", "inherits": "base",
      "cacheVariables": { "CMAKE_BUILD_TYPE": "RelWithDebInfo", "JSRF_EXPECT_ARCH": "x86" } },
    { "name": "win-x64-debug", "inherits": "base",
      "cacheVariables": { "CMAKE_BUILD_TYPE": "Debug", "JSRF_EXPECT_ARCH": "x64" } }
  ],
  "buildPresets": [
    { "name": "win-x86-debug", "configurePreset": "win-x86-debug" },
    { "name": "win-x86-release", "configurePreset": "win-x86-release" },
    { "name": "win-x64-debug", "configurePreset": "win-x64-debug" }
  ],
  "testPresets": [
    { "name": "win-x86-debug", "configurePreset": "win-x86-debug", "output": { "outputOnFailure": true } },
    { "name": "win-x86-release", "configurePreset": "win-x86-release", "output": { "outputOnFailure": true } },
    { "name": "win-x64-debug", "configurePreset": "win-x64-debug", "output": { "outputOnFailure": true } }
  ]
}
```

- [ ] **Step 5: Write the root `CMakeLists.txt`**

```cmake
cmake_minimum_required(VERSION 3.28)
project(jsrf LANGUAGES C CXX)

if(NOT MSVC)
  message(FATAL_ERROR "jsrf currently builds with MSVC only; use scripts/build.ps1")
endif()

# The preset says which architecture it expects; catch configuring in the wrong dev shell.
if(JSRF_EXPECT_ARCH STREQUAL "x86" AND NOT CMAKE_SIZEOF_VOID_P EQUAL 4)
  message(FATAL_ERROR "preset expects x86 but the compiler targets x64 (wrong developer shell?)")
endif()
if(JSRF_EXPECT_ARCH STREQUAL "x64" AND NOT CMAKE_SIZEOF_VOID_P EQUAL 8)
  message(FATAL_ERROR "preset expects x64 but the compiler targets x86 (wrong developer shell?)")
endif()

# jsrf.exe's fixed layout depends on no incremental-link thunks anywhere.
set(CMAKE_EXE_LINKER_FLAGS_DEBUG "/DEBUG /INCREMENTAL:NO")
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
add_compile_options(/W4 /permissive- /utf-8 /Zc:__cplusplus)
add_compile_definitions(WIN32_LEAN_AND_MEAN NOMINMAX)

set(JSRF_BUILD_HOST OFF)
if(WIN32 AND CMAKE_SIZEOF_VOID_P EQUAL 4)
  set(JSRF_BUILD_HOST ON)
endif()

add_library(doctest INTERFACE)
target_include_directories(doctest INTERFACE ${CMAKE_SOURCE_DIR}/external/doctest)

enable_testing()
if(JSRF_BUILD_HOST)
  add_subdirectory(host)
endif()
add_subdirectory(tests)
```

- [ ] **Step 6: Write the placeholder host and the test skeleton**

`host/CMakeLists.txt`:
```cmake
add_executable(jsrf main.cpp)
target_compile_features(jsrf PRIVATE cxx_std_20)
add_test(NAME host_runs COMMAND jsrf)
```

`host/main.cpp`:
```cpp
#include <cstdio>

int main() {
    std::puts("jsrf host: not implemented yet (M1)");
    return 0;
}
```

`tests/CMakeLists.txt`:
```cmake
add_executable(jsrf_tests test_main.cpp test_smoke.cpp)
target_link_libraries(jsrf_tests PRIVATE doctest)
target_compile_features(jsrf_tests PRIVATE cxx_std_20)
target_compile_definitions(jsrf_tests PRIVATE
  JSRF_SOURCE_DIR="${CMAKE_SOURCE_DIR}"
  JSRF_EXPECTED_POINTER_SIZE=${CMAKE_SIZEOF_VOID_P})
add_test(NAME unit COMMAND jsrf_tests)
```

`tests/test_main.cpp`:
```cpp
#define DOCTEST_CONFIG_IMPLEMENT_WITH_MAIN
#include <doctest/doctest.h>
```

`tests/test_smoke.cpp`:
```cpp
#include <doctest/doctest.h>

TEST_CASE("test binary targets the architecture CMake configured") {
    CHECK(sizeof(void*) == JSRF_EXPECTED_POINTER_SIZE);
}
```

- [ ] **Step 7: Build and test both presets**

Run (PowerShell):
```powershell
& "C:\Users\jaylo\JSRF Decompilation\scripts\build.ps1" -Preset win-x86-debug
& "C:\Users\jaylo\JSRF Decompilation\scripts\build.ps1" -Preset win-x64-debug
```
Expected:
- x86 run: ctest reports `100% tests passed, 0 tests failed out of 2` (`unit`, `host_runs`).
- x64 run: `out of 1` (`unit`).
- If `Enter-VsDevShell` fails, run `vswhere -latest -products * -property installationPath` and confirm it prints `C:\Program Files (x86)\Microsoft Visual Studio\18\BuildTools`.

- [ ] **Step 8: Commit**

```bash
cd "/c/Users/jaylo/JSRF Decompilation" && git add .gitattributes .gitmodules external/doctest CMakeLists.txt CMakePresets.json scripts host tests docs .gitignore && git commit -m "Scaffold CMake build, presets, doctest, placeholder host

Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>"
```

## Task 2: Export `functions.csv` and `kernel_imports.csv`, with validator

**Files:**
- Create: `tools/ghidra/ExportSymbols.java`, `tools/validate_symbols.py`, `symbols/functions.csv` (generated), `symbols/kernel_imports.csv` (generated)
- Modify: `CMakeLists.txt` (add the `validate_symbols` test)

**Interfaces:**
- Produces:
  - **`ExportSymbols.java`**, the run entry point. Later tasks add `export*()` methods and calls in `run()`. It also defines these helpers, which later tasks reuse:
    - `libraryOf(String name, String section)` → `"D3D8"|"DSOUND"|"XGRAPHC"|"XAPILIB"|"CRT"|null`
    - `libraryOf(Function)`, `sectionOf(Address)`, `originOf(String library)`
    - `q(String)` (CSV quoting), `hex8(long)`
    - `writeCsv(String file, String header, List<String> rows)`
    - `thunkTableAddress()`
  - **`validate_symbols.py`**, with a `CHECKS` list that later tasks append to.
  - **CSV formats** exactly as in spec §12.1.

**Ghidra facts used:**
- The program is `default.xbe` in project `/JSRF.XBOX`, image base `0x10000`, with a `headers` memory block.
- Thunk slots hold raw `0x80000000|ordinal` values (slot 0 = `0x800000BB`).
- Named XDK functions already exist (for example `D3DDevice_SetRenderState_Simple` at `0x0018E930`, `D3DDevice_Swap` at `0x00198F10`, `DirectSoundCreate` at `0x001A0D9C`).

- [ ] **Step 1: One-time Ghidra setup (needs the user if not already done)**

1. In Ghidra's Script Manager, use **Manage Script Directories** and add `C:\Users\jaylo\JSRF Decompilation\tools\ghidra`.
2. To run scripts through the MCP, Ghidra must have been started with `GHIDRA_MCP_ALLOW_SCRIPTS=1`. Check by calling `mcp__ghidra__list_scripts` with filter `ExportSymbols` after Step 4.
3. If MCP script execution is disabled, **stop and ask the user** to either:
   - enable it and restart Ghidra, or
   - run `ExportSymbols.java` from the Script Manager themselves. With no arguments it prompts for the output directory, so they pick `C:\Users\jaylo\JSRF Decompilation\symbols`.

- [ ] **Step 2: Write the validator (the failing test)**

`tools/validate_symbols.py`:
```python
#!/usr/bin/env python3
"""Validate symbols/* against the format rules and verified facts in
docs/superpowers/specs/2026-10-01-jsrf-decomp-architecture-design.md (§4, §12.1).

Usage: python tools/validate_symbols.py <symbols-dir>
Exits 0 when everything checks out, 1 otherwise (every problem is printed).
"""
import csv
import io
import re
import sys
from pathlib import Path

ADDR = re.compile(r"^0x[0-9A-F]{8}$")
problems = []


def fail(msg):
    problems.append(msg)


def load(dirpath, name, header):
    """Returns the rows of dirpath/name as dicts, after checking LF-only and the exact header."""
    path = dirpath / name
    if not path.exists():
        fail(f"{name}: missing")
        return []
    raw = path.read_bytes()
    if b"\r" in raw:
        fail(f"{name}: contains CR characters (must be LF only)")
    rows = list(csv.reader(io.StringIO(raw.decode("utf-8"), newline="")))
    if not rows or rows[0] != header:
        fail(f"{name}: header must be {','.join(header)}, got {rows[0] if rows else 'nothing'}")
        return []
    out = []
    for i, r in enumerate(rows[1:], start=2):
        if len(r) != len(header):
            fail(f"{name}: line {i} has {len(r)} fields, expected {len(header)}")
            continue
        out.append(dict(zip(header, r)))
    return out


def check_sorted(name, rows, key="address", unique=True):
    prev = -1
    for r in rows:
        a = r[key]
        if not ADDR.match(a):
            fail(f"{name}: bad {key} {a!r}")
            continue
        v = int(a, 16)
        if v < prev or (unique and v == prev):
            fail(f"{name}: not sorted{'/unique' if unique else ''} at {a}")
        prev = v


def expect(by_addr, file, addr, **fields):
    r = by_addr.get(addr)
    if r is None:
        fail(f"{file}: expected a row at {addr}")
        return
    for k, v in fields.items():
        if r[k] != v:
            fail(f"{file}: {addr} has {k}={r[k]!r}, expected {v!r}")


def check_functions(d):
    rows = load(d, "functions.csv", ["address", "size", "name", "section", "origin"])
    check_sorted("functions.csv", rows)
    if len(rows) < 5000:
        fail(f"functions.csv: only {len(rows)} rows, expected more than 5000")
    for r in rows:
        if r["origin"] not in {"xdk", "crt", "game"}:
            fail(f"functions.csv: {r['address']} has bad origin {r['origin']!r}")
        if not r["size"].isdigit() or int(r["size"]) <= 0:
            fail(f"functions.csv: {r['address']} has bad size {r['size']!r}")
    by_addr = {r["address"]: r for r in rows}
    expect(by_addr, "functions.csv", "0x0018E930", name="D3DDevice_SetRenderState_Simple", section="D3D", origin="xdk")
    expect(by_addr, "functions.csv", "0x00198F10", name="D3DDevice_Swap", origin="xdk")
    expect(by_addr, "functions.csv", "0x001A0D9C", name="DirectSoundCreate", origin="xdk")
    if "0x00148023" not in by_addr:
        fail("functions.csv: no function at the XBE entry point 0x00148023")


# slot -> (ordinal, name), decoded from the raw thunk table (spec §4).
KERNEL_SPOT_CHECKS = {0: (187, "NtClose"), 1: (190, "NtCreateFile"), 15: (16, "ExEventObjectType"),
                      119: (95, "KeBugCheck")}


def check_kernel_imports(d):
    rows = load(d, "kernel_imports.csv", ["slot", "thunk_address", "ordinal", "name"])
    if len(rows) != 120:
        fail(f"kernel_imports.csv: {len(rows)} rows, expected 120")
    seen = set()
    for i, r in enumerate(rows):
        if r["slot"] != str(i):
            fail(f"kernel_imports.csv: row {i} has slot {r['slot']}")
        want = f"0x{0x001C3F60 + 4 * i:08X}"
        if r["thunk_address"] != want:
            fail(f"kernel_imports.csv: slot {i} thunk_address {r['thunk_address']}, expected {want}")
        if not r["ordinal"].isdigit():
            fail(f"kernel_imports.csv: slot {i} bad ordinal {r['ordinal']!r}")
            continue
        o = int(r["ordinal"])
        if o in seen:
            fail(f"kernel_imports.csv: ordinal {o} imported twice")
        seen.add(o)
    for slot, (ordinal, name) in KERNEL_SPOT_CHECKS.items():
        if slot < len(rows):
            r = rows[slot]
            if r["ordinal"] != str(ordinal) or (r["name"] and r["name"] != name):
                fail(f"kernel_imports.csv: slot {slot} is {r['ordinal']} {r['name']!r}, expected {ordinal} {name}")


CHECKS = [check_functions, check_kernel_imports]


def main():
    if len(sys.argv) != 2:
        print(__doc__)
        return 2
    d = Path(sys.argv[1])
    for check in CHECKS:
        check(d)
    for p in problems:
        print("FAIL:", p)
    if not problems:
        print("symbols OK")
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())
```

Add to the end of the root `CMakeLists.txt`:
```cmake
find_package(Python3 COMPONENTS Interpreter REQUIRED)
add_test(NAME validate_symbols
  COMMAND Python3::Interpreter ${CMAKE_SOURCE_DIR}/tools/validate_symbols.py ${CMAKE_SOURCE_DIR}/symbols)
```

- [ ] **Step 3: Run the validator to see it fail**

Run:
```bash
cd "/c/Users/jaylo/JSRF Decompilation" && python tools/validate_symbols.py symbols; echo "exit=$?"
```
Expected: `FAIL: functions.csv: missing`, `FAIL: kernel_imports.csv: missing`, and `exit=1`.

- [ ] **Step 4: Write `ExportSymbols.java`**

`tools/ghidra/ExportSymbols.java`:
```java
// Exports the symbol data the JSRF host needs from the current program (default.xbe).
// Usage: one script argument = output directory (spaces allowed; all args are joined),
// or no arguments to be prompted. Output is deterministic: address order, LF, UTF-8.
// Spec: docs/superpowers/specs/2026-10-01-jsrf-decomp-architecture-design.md §12.1
// @category JSRF
import ghidra.app.script.GhidraScript;
import ghidra.program.model.address.Address;
import ghidra.program.model.listing.Function;
import ghidra.program.model.mem.Memory;
import ghidra.program.model.mem.MemoryBlock;
import ghidra.program.model.symbol.ExternalReference;
import ghidra.program.model.symbol.Reference;
import ghidra.program.model.symbol.Symbol;
import java.io.File;
import java.io.Writer;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.ArrayList;
import java.util.List;
import java.util.Set;

public class ExportSymbols extends GhidraScript {
    static final Set<String> XDK_SECTIONS = Set.of("D3D", "DSOUND", "XGRPH", "XPP");
    static final long THUNK_KEY_RETAIL = 0x5B6D40B6L;
    static final long THUNK_KEY_DEBUG = 0xEFB1F152L;

    private File outDir;

    @Override
    public void run() throws Exception {
        String[] args = getScriptArgs();
        outDir = args.length > 0 ? new File(String.join(" ", args))
                                 : askDirectory("JSRF symbols output directory", "Export");
        outDir.mkdirs();
        exportFunctions();
        exportKernelImports();
        println("JSRF symbols exported to " + outDir);
    }

    // ---- classification (spec §12.1, xdk.csv column notes) ----------------

    /** Library a function belongs to, or null for game code. */
    static String libraryOf(String name, String section) {
        if (section.equals("D3D")) return "D3D8";
        if (section.equals("DSOUND")) return "DSOUND";
        if (section.equals("XGRPH")) return "XGRAPHC";
        if (section.equals("XPP")) return "XAPILIB";
        if (name.startsWith("FUN_") || name.startsWith("thunk_FUN_")) return null;
        if (name.startsWith("D3D") || name.startsWith("CDevice") || name.startsWith("CMiniport")
                || name.startsWith("d3d__")) return "D3D8";
        if (name.startsWith("DirectSound") || name.startsWith("CDirectSound") || name.startsWith("IDirectSound")
                || name.startsWith("CMcpx") || name.startsWith("DSound") || name.startsWith("XAudio")
                || name.startsWith("dsound__")) return "DSOUND";
        if ((name.startsWith("XG") && !name.startsWith("XGet")) || name.startsWith("xgraph__")) return "XGRAPHC";
        if (name.startsWith("_") || name.startsWith("?") || name.startsWith("crt__")) return "CRT";
        return "XAPILIB";
    }

    String sectionOf(Address a) {
        MemoryBlock b = currentProgram.getMemory().getBlock(a);
        return b == null ? "" : b.getName();
    }

    String libraryOf(Function f) {
        return libraryOf(f.getName(), sectionOf(f.getEntryPoint()));
    }

    static String originOf(String library) {
        if (library == null) return "game";
        return library.equals("CRT") ? "crt" : "xdk";
    }

    static long sizeOf(Function f) {
        return f.getBody().getMaxAddress().subtract(f.getEntryPoint()) + 1;
    }

    // ---- output helpers ---------------------------------------------------

    static String q(String s) {
        if (s.contains(",") || s.contains("\"") || s.contains("\n")) {
            return "\"" + s.replace("\"", "\"\"") + "\"";
        }
        return s;
    }

    static String hex8(long v) {
        return String.format("0x%08X", v);
    }

    void writeCsv(String file, String header, List<String> rows) throws Exception {
        try (Writer w = Files.newBufferedWriter(new File(outDir, file).toPath(), StandardCharsets.UTF_8)) {
            w.write(header);
            w.write("\n");
            for (String r : rows) {
                w.write(r);
                w.write("\n");
            }
        }
    }

    // ---- functions.csv ----------------------------------------------------

    void exportFunctions() throws Exception {
        List<String> rows = new ArrayList<>();
        for (Function f : currentProgram.getFunctionManager().getFunctions(true)) {
            if (f.isExternal()) continue;
            String section = sectionOf(f.getEntryPoint());
            rows.add(String.join(",", hex8(f.getEntryPoint().getOffset()), Long.toString(sizeOf(f)),
                    q(f.getName()), section, originOf(libraryOf(f.getName(), section))));
        }
        writeCsv("functions.csv", "address,size,name,section,origin", rows);
    }

    // ---- kernel_imports.csv -----------------------------------------------

    long thunkTableAddress() throws Exception {
        Memory mem = currentProgram.getMemory();
        long base = currentProgram.getImageBase().getOffset();
        long enc = mem.getInt(toAddr(base + 0x158)) & 0xFFFFFFFFL;
        long retail = enc ^ THUNK_KEY_RETAIL;
        if (mem.getBlock(toAddr(retail)) != null) return retail;
        return enc ^ THUNK_KEY_DEBUG;
    }

    String kernelImportName(Address slot) {
        for (Reference r : getReferencesFrom(slot)) {
            if (r instanceof ExternalReference) {
                return ((ExternalReference) r).getExternalLocation().getLabel();
            }
        }
        Symbol s = getSymbolAt(slot);
        if (s == null) return "";
        String n = s.getName();
        if (n.startsWith("PTR_")) return n.substring(4);
        return n.startsWith("DAT_") ? "" : n;
    }

    void exportKernelImports() throws Exception {
        Memory mem = currentProgram.getMemory();
        long thunk = thunkTableAddress();
        List<String> rows = new ArrayList<>();
        for (int slot = 0; slot < 1024; slot++) {
            Address a = toAddr(thunk + 4L * slot);
            long v = mem.getInt(a) & 0xFFFFFFFFL;
            if (v == 0) break;
            rows.add(String.join(",", Integer.toString(slot), hex8(a.getOffset()),
                    Long.toString(v & 0x7FFFFFFFL), q(kernelImportName(a))));
        }
        writeCsv("kernel_imports.csv", "slot,thunk_address,ordinal,name", rows);
    }
}
```

- [ ] **Step 5: Run the export**

Through the MCP, call `mcp__ghidra__run_ghidra_script` with:
- `script_name`: `ExportSymbols.java`
- `program`: `default.xbe`
- `args`: `C:\Users\jaylo\JSRF Decompilation\symbols`

Expected output contains `JSRF symbols exported to C:\Users\jaylo\JSRF Decompilation\symbols`. If the call reports scripts disabled, follow Step 1.3.

- [ ] **Step 6: Run the validator to see it pass**

Run:
```bash
cd "/c/Users/jaylo/JSRF Decompilation" && python tools/validate_symbols.py symbols; echo "exit=$?"
```
Expected: `symbols OK` and `exit=0`.

If a `name` spot check fails because the name column is empty, `kernelImportName` found no label. Print what Ghidra has with `mcp__ghidra__get_xrefs_from`/`get_function_labels` at `0x001C3F60` and adjust the lookup. **Do not** loosen the validator.

- [ ] **Step 7: Check determinism**

Run the export a second time into `C:\Users\jaylo\AppData\Local\Temp\jsrf-sym2` (same MCP call, different `args`), then:
```bash
diff -r "/c/Users/jaylo/JSRF Decompilation/symbols" /c/Users/jaylo/AppData/Local/Temp/jsrf-sym2 && echo IDENTICAL
```
Expected: `IDENTICAL`.

- [ ] **Step 8: Run the full test suite and commit**

```powershell
& "C:\Users\jaylo\JSRF Decompilation\scripts\build.ps1" -Preset win-x86-debug
```
Expected: 3/3 tests pass (`unit`, `host_runs`, `validate_symbols`).

```bash
cd "/c/Users/jaylo/JSRF Decompilation" && git add tools symbols CMakeLists.txt && git commit -m "Export functions and kernel imports from Ghidra, with validator

Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>"
```

## Task 3: Export `fs_accesses.csv` and `header_refs.csv`

**Files:**
- Modify: `tools/ghidra/ExportSymbols.java`, `tools/validate_symbols.py`
- Create (generated): `symbols/fs_accesses.csv`, `symbols/header_refs.csv`

**Interfaces:**
- Consumes: `ExportSymbols` helpers from Task 2 (`q`, `hex8`, `writeCsv`, `libraryOf(Function)`, `sectionOf`).
- Produces:
  - `fs_accesses.csv` (`address,length,bytes,disasm,fs_offset,function_address,function,class`) and `header_refs.csv` (`address,function,target,ref_type`).
  - Two fields that Task 4 reads:
    - `List<long[]> dynamicFsSites`, each `{instructionAddress, functionAddressOr0}`,
    - `List<String> headerReadWriteRows`.

**Ground truth (checked in Ghidra, used by the validator):**

| Address | Disassembly | Bytes |
|---|---|---|
| `0x0017E3F8` | `MOVZX EAX,byte ptr FS:[0x24]` | `640FB60524000000` |
| `0x0017E40E` | `MOV EAX,FS:[0x28]` | `64A128000000` |
| `0x0017E41F` | `MOV ECX,dword ptr FS:[0x4]` | `648B0D04000000` |
| `0x00147FA7` | `MOV EAX,FS:[0x28]` | |

About 900 instructions are `fs:[0]` (SEH).

- [ ] **Step 1: Add the failing validator checks**

In `tools/validate_symbols.py`, add these functions above `CHECKS`:
```python
def check_fs_accesses(d):
    header = ["address", "length", "bytes", "disasm", "fs_offset", "function_address", "function", "class"]
    rows = load(d, "fs_accesses.csv", header)
    check_sorted("fs_accesses.csv", rows)
    tib = 0
    for r in rows:
        if r["class"] not in {"tib", "kpcr", "dynamic"}:
            fail(f"fs_accesses.csv: {r['address']} bad class {r['class']!r}")
        if not re.fullmatch(r"[0-9A-F]+", r["bytes"]) or len(r["bytes"]) != 2 * int(r["length"]):
            fail(f"fs_accesses.csv: {r['address']} bytes/length mismatch")
        if r["class"] == "dynamic":
            if r["fs_offset"] != "":
                fail(f"fs_accesses.csv: {r['address']} dynamic row must have empty fs_offset")
        elif not ADDR.match(r["fs_offset"]):
            fail(f"fs_accesses.csv: {r['address']} bad fs_offset {r['fs_offset']!r}")
        elif (r["fs_offset"] == "0x00000000") != (r["class"] == "tib"):
            fail(f"fs_accesses.csv: {r['address']} class {r['class']} does not match offset {r['fs_offset']}")
        if r["function_address"] and not ADDR.match(r["function_address"]):
            fail(f"fs_accesses.csv: {r['address']} bad function_address")
        tib += r["class"] == "tib"
    if tib < 800:
        fail(f"fs_accesses.csv: only {tib} tib rows, expected at least 800 (SEH frames)")
    by_addr = {r["address"]: r for r in rows}
    expect(by_addr, "fs_accesses.csv", "0x0017E3F8", length="8", bytes="640FB60524000000", fs_offset="0x00000024", **{"class": "kpcr"})
    expect(by_addr, "fs_accesses.csv", "0x0017E40E", length="6", bytes="64A128000000", fs_offset="0x00000028", **{"class": "kpcr"})
    expect(by_addr, "fs_accesses.csv", "0x0017E41F", length="7", bytes="648B0D04000000", fs_offset="0x00000004", **{"class": "kpcr"})
    expect(by_addr, "fs_accesses.csv", "0x00147FA7", fs_offset="0x00000028", **{"class": "kpcr"})


def check_header_refs(d):
    rows = load(d, "header_refs.csv", ["address", "function", "target", "ref_type"])
    check_sorted("header_refs.csv", rows, unique=False)
    for r in rows:
        if not ADDR.match(r["target"]) or not (0x10000 <= int(r["target"], 16) <= 0x10FFF):
            fail(f"header_refs.csv: {r['address']} target {r['target']!r} outside the header page")
```
Then change the list to:
```python
CHECKS = [check_functions, check_kernel_imports, check_fs_accesses, check_header_refs]
```

Run:
```bash
cd "/c/Users/jaylo/JSRF Decompilation" && python tools/validate_symbols.py symbols; echo "exit=$?"
```
Expected: `FAIL: fs_accesses.csv: missing`, `FAIL: header_refs.csv: missing`, and `exit=1`.

- [ ] **Step 2: Add the exporters to `ExportSymbols.java`**

Add these imports next to the existing ones:
```java
import ghidra.program.model.address.AddressIterator;
import ghidra.program.model.address.AddressSet;
import ghidra.program.model.listing.Instruction;
import ghidra.program.model.symbol.ReferenceManager;
import java.util.Comparator;
```

Add the fields below `private File outDir;`:
```java
    /** {instructionAddress, functionAddressOr0} of every class=dynamic fs: site (read by the coverage report). */
    final List<long[]> dynamicFsSites = new ArrayList<>();
    /** header_refs.csv rows whose ref_type is READ or WRITE (read by the coverage report). */
    final List<String> headerReadWriteRows = new ArrayList<>();
```

In `run()`, after `exportKernelImports();`, add:
```java
        exportFsAccesses();
        exportHeaderRefs();
```

Add these members to the class:
```java
    // ---- fs_accesses.csv --------------------------------------------------

    static boolean isPrefix(int x) {
        return x == 0x26 || x == 0x2E || x == 0x36 || x == 0x3E || x == 0x64 || x == 0x65
                || x == 0x66 || x == 0x67 || x == 0xF0 || x == 0xF2 || x == 0xF3;
    }

    static long le32(byte[] b, int i) {
        if (i + 4 > b.length) return -1;
        return (b[i] & 0xFFL) | (b[i + 1] & 0xFFL) << 8 | (b[i + 2] & 0xFFL) << 16 | (b[i + 3] & 0xFFL) << 24;
    }

    static String hexBytes(byte[] b) {
        StringBuilder sb = new StringBuilder();
        for (byte x : b) sb.append(String.format("%02X", x & 0xFF));
        return sb.toString();
    }

    /**
     * For an instruction with an FS segment prefix, returns {disp32} for an absolute fs:[disp32] operand
     * or {-1} for register-relative addressing. Returns null when there is no FS prefix.
     */
    static long[] decodeFs(byte[] b) {
        int i = 0;
        boolean fs = false;
        while (i < b.length && isPrefix(b[i] & 0xFF)) {
            if ((b[i] & 0xFF) == 0x64) fs = true;
            i++;
        }
        if (!fs || i >= b.length) return null;
        int op = b[i++] & 0xFF;
        if (op == 0x0F) {
            if (i >= b.length) return null;
            op = 0x0F00 | (b[i++] & 0xFF);
        }
        if (op >= 0xA0 && op <= 0xA3) return new long[] { le32(b, i) };   // moffs32 forms
        if (i >= b.length) return null;
        int modrm = b[i] & 0xFF;
        if ((modrm >> 6) == 0 && (modrm & 7) == 5) return new long[] { le32(b, i + 1) };
        return new long[] { -1 };
    }

    void exportFsAccesses() throws Exception {
        List<String> rows = new ArrayList<>();
        for (Instruction ins : currentProgram.getListing().getInstructions(true)) {
            byte[] b = ins.getBytes();
            long[] fs = decodeFs(b);
            if (fs == null) continue;
            long disp = fs[0];
            String cls = disp < 0 ? "dynamic" : (disp == 0 ? "tib" : "kpcr");
            Function f = getFunctionContaining(ins.getAddress());
            long fAddr = f == null ? 0 : f.getEntryPoint().getOffset();
            if (cls.equals("dynamic")) dynamicFsSites.add(new long[] { ins.getAddress().getOffset(), fAddr });
            rows.add(String.join(",", hex8(ins.getAddress().getOffset()), Integer.toString(b.length), hexBytes(b),
                    q(ins.toString()), disp < 0 ? "" : hex8(disp), f == null ? "" : hex8(fAddr),
                    f == null ? "" : q(f.getName()), cls));
        }
        writeCsv("fs_accesses.csv", "address,length,bytes,disasm,fs_offset,function_address,function,class", rows);
    }

    // ---- header_refs.csv --------------------------------------------------

    record HeaderRef(long from, long to, String row, boolean readWrite) {}

    void exportHeaderRefs() throws Exception {
        long base = currentProgram.getImageBase().getOffset();
        AddressSet page = new AddressSet(toAddr(base), toAddr(base + 0xFFF));
        ReferenceManager rm = currentProgram.getReferenceManager();
        List<HeaderRef> refs = new ArrayList<>();
        AddressIterator it = rm.getReferenceDestinationIterator(page, true);
        while (it.hasNext()) {
            Address to = it.next();
            for (Reference r : getReferencesTo(to)) {
                Address from = r.getFromAddress();
                Function f = getFunctionContaining(from);
                if (f != null) {
                    String lib = libraryOf(f);
                    if (lib != null && !lib.equals("CRT")) continue;   // XDK code is replaced
                } else if (XDK_SECTIONS.contains(sectionOf(from))) {
                    continue;
                }
                String type = r.getReferenceType().getName();
                String row = String.join(",", hex8(from.getOffset()), f == null ? "" : q(f.getName()),
                        hex8(to.getOffset()), type);
                refs.add(new HeaderRef(from.getOffset(), to.getOffset(), row,
                        type.equals("READ") || type.equals("WRITE")));
            }
        }
        refs.sort(Comparator.comparingLong(HeaderRef::from).thenComparingLong(HeaderRef::to));
        List<String> rows = new ArrayList<>();
        for (HeaderRef h : refs) {
            rows.add(h.row());
            if (h.readWrite()) headerReadWriteRows.add(h.row());
        }
        writeCsv("header_refs.csv", "address,function,target,ref_type", rows);
    }
```

- [ ] **Step 3: Export again and validate**

Repeat the Task 2 Step 5 MCP call, then run:
```bash
cd "/c/Users/jaylo/JSRF Decompilation" && python tools/validate_symbols.py symbols; echo "exit=$?"
```
Expected: `symbols OK` and `exit=0`.

If the `0x00147FA7` row is missing, Ghidra may not have that instruction disassembled. Run `mcp__ghidra__disassemble_bytes` at `0x00147FA7` (length 16), save with `mcp__ghidra__save_program`, and export again.

- [ ] **Step 4: Check determinism**

Export into `C:\Users\jaylo\AppData\Local\Temp\jsrf-sym2` again, then run:
```bash
diff -r "/c/Users/jaylo/JSRF Decompilation/symbols" /c/Users/jaylo/AppData/Local/Temp/jsrf-sym2 && echo IDENTICAL
```
Expected: `IDENTICAL`.

- [ ] **Step 5: Commit**

```bash
cd "/c/Users/jaylo/JSRF Decompilation" && git add tools symbols && git commit -m "Export fs: accesses and header-page references

Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>"
```

## Task 4: Export `xdk.csv` and `xdk_coverage.md`, with redirect overrides

**Files:**
- Modify: `tools/ghidra/ExportSymbols.java`, `tools/validate_symbols.py`
- Create: `symbols/redirect_overrides.csv` (hand-written, header only for now)
- Create (generated): `symbols/xdk.csv`, `symbols/xdk_coverage.md`

**Interfaces:**
- Consumes:
  - From Task 2: `libraryOf(String, String)`, `libraryOf(Function)`, `sectionOf`, `q`, `hex8`, `writeCsv`, `thunkTableAddress()`.
  - From Task 3: `hexBytes`, `dynamicFsSites`, `headerReadWriteRows`.
- Produces: `xdk.csv` (`address,name,library,callconv,redirect,prologue`), exactly per the spec §12.1 column notes, which the host's `SymbolDb` (Task 8) reads. Also `xdk_coverage.md`.

**Redirect rule (spec §12.1):** a function is `yes` if any reference to its entry (call or data) comes from either:
- a function whose library is `null` (game) or `CRT`, or
- a non-function address outside the XDK sections.

Then the exceptions apply in order:
1. CRT → `no`.
2. Size < 5 → `no`.
3. `redirect_overrides.csv` wins over everything.

- [ ] **Step 1: Add the overrides file**

`symbols/redirect_overrides.csv` (header line only, LF):
```csv
address,redirect,reason
```

- [ ] **Step 2: Add the failing validator checks**

Add to `tools/validate_symbols.py` above `CHECKS`:
```python
def check_xdk(d):
    rows = load(d, "xdk.csv", ["address", "name", "library", "callconv", "redirect", "prologue"])
    check_sorted("xdk.csv", rows)
    funcs = {r["address"]: r for r in load(d, "functions.csv", ["address", "size", "name", "section", "origin"])}
    for r in rows:
        a = r["address"]
        if r["library"] not in {"D3D8", "DSOUND", "XAPILIB", "XGRAPHC", "CRT"}:
            fail(f"xdk.csv: {a} bad library {r['library']!r}")
        if r["callconv"] not in {"stdcall", "cdecl", "thiscall", "fastcall", "unknown"}:
            fail(f"xdk.csv: {a} bad callconv {r['callconv']!r}")
        if r["redirect"] not in {"yes", "no"}:
            fail(f"xdk.csv: {a} bad redirect {r['redirect']!r}")
        if not re.fullmatch(r"(?:[0-9A-F]{2}){5,}", r["prologue"]):
            fail(f"xdk.csv: {a} prologue must be at least 5 hex bytes")
        if r["library"] == "CRT" and r["redirect"] != "no":
            fail(f"xdk.csv: {a} is CRT but redirect={r['redirect']}")
        f = funcs.get(a)
        if f is None or f["origin"] not in {"xdk", "crt"}:
            fail(f"xdk.csv: {a} is not an xdk/crt function in functions.csv")
    by_addr = {r["address"]: r for r in rows}
    expect(by_addr, "xdk.csv", "0x0018E930", name="D3DDevice_SetRenderState_Simple", library="D3D8")
    expect(by_addr, "xdk.csv", "0x00198F10", name="D3DDevice_Swap", library="D3D8", redirect="yes")
    expect(by_addr, "xdk.csv", "0x001A0D9C", name="DirectSoundCreate", library="DSOUND", redirect="yes")
    overrides = load(d, "redirect_overrides.csv", ["address", "redirect", "reason"])
    for o in overrides:
        r = by_addr.get(o["address"])
        if r is None or r["redirect"] != o["redirect"]:
            fail(f"redirect_overrides.csv: {o['address']} override not reflected in xdk.csv")
    # Every kpcr fs: site the host will rewrite (i.e. not inside a redirect=yes function) must use a
    # form host/patch/fs_rewrite.cpp supports: A1/A3 moffs, or 8B/89/0FB6/0FB7 with modrm 00-reg-101, reg != ESP.
    supported = re.compile(r"^64(A1|A3|8B(05|0D|15|1D|2D|35|3D)|89(05|0D|15|1D|2D|35|3D)|0FB[67](05|0D|15|1D|2D|35|3D))")
    redirected = {a for a, r in by_addr.items() if r["redirect"] == "yes"}
    fs_header = ["address", "length", "bytes", "disasm", "fs_offset", "function_address", "function", "class"]
    for s in load(d, "fs_accesses.csv", fs_header):
        if s["class"] == "kpcr" and s["function_address"] not in redirected and not supported.match(s["bytes"]):
            fail(f"fs_accesses.csv: kpcr site {s['address']} ({s['disasm']}) uses a form the rewriter does not support")


def check_coverage(d):
    p = d / "xdk_coverage.md"
    if not p.exists():
        fail("xdk_coverage.md: missing")
    elif not p.read_text(encoding="utf-8").startswith("# XDK coverage"):
        fail("xdk_coverage.md: must start with '# XDK coverage'")
```
Change the list to:
```python
CHECKS = [check_functions, check_kernel_imports, check_fs_accesses, check_header_refs, check_xdk, check_coverage]
```

Run the validator. Expected: `FAIL: xdk.csv: missing`, `FAIL: xdk_coverage.md: missing`, `exit=1`.

- [ ] **Step 3: Add the xdk and coverage exporters to `ExportSymbols.java`**

Add these imports:
```java
import java.util.HashMap;
import java.util.HashSet;
import java.util.Map;
import java.util.TreeMap;
```

In `run()`, after `exportHeaderRefs();`, add:
```java
        Set<Long> redirected = exportXdk();
        exportCoverage(redirected);
```

Add these members:
```java
    // ---- xdk.csv ----------------------------------------------------------

    static final int MIN_PATCH_BYTES = 5;
    /** "0x%08X name (size)" of library functions too small to patch (read by the coverage report). */
    final List<String> tooSmall = new ArrayList<>();

    Map<Long, String> loadOverrides() throws Exception {
        Map<Long, String> m = new HashMap<>();
        File f = new File(outDir, "redirect_overrides.csv");
        if (!f.exists()) return m;
        List<String> lines = Files.readAllLines(f.toPath(), StandardCharsets.UTF_8);
        for (int i = 1; i < lines.size(); i++) {
            String line = lines.get(i).trim();
            if (line.isEmpty()) continue;
            String[] p = line.split(",", 3);
            m.put(Long.decode(p[0]), p[1]);
        }
        return m;
    }

    static String callconv(Function f) {
        String c = f.getCallingConventionName();
        if (c == null) return "unknown";
        switch (c) {
            case "__stdcall": return "stdcall";
            case "__cdecl": return "cdecl";
            case "__thiscall": return "thiscall";
            case "__fastcall": return "fastcall";
            default: return "unknown";
        }
    }

    boolean referencedFromOutsideXdk(Function f) {
        for (Reference r : getReferencesTo(f.getEntryPoint())) {
            Address from = r.getFromAddress();
            Function caller = getFunctionContaining(from);
            if (caller != null) {
                String lib = libraryOf(caller);
                if (lib == null || lib.equals("CRT")) return true;
            } else if (!XDK_SECTIONS.contains(sectionOf(from))) {
                return true;
            }
        }
        return false;
    }

    String prologue(Function f) throws Exception {
        StringBuilder sb = new StringBuilder();
        Address a = f.getEntryPoint();
        int n = 0;
        while (n < MIN_PATCH_BYTES) {
            Instruction ins = getInstructionAt(a);
            byte[] b = ins == null ? getBytes(a, MIN_PATCH_BYTES - n) : ins.getBytes();
            sb.append(hexBytes(b));
            n += b.length;
            a = a.add(b.length);
        }
        return sb.toString();
    }

    /** Writes xdk.csv; returns the entry addresses with redirect=yes. */
    Set<Long> exportXdk() throws Exception {
        Map<Long, String> overrides = loadOverrides();
        Set<Long> redirected = new HashSet<>();
        List<String> rows = new ArrayList<>();
        for (Function f : currentProgram.getFunctionManager().getFunctions(true)) {
            if (f.isExternal()) continue;
            String lib = libraryOf(f);
            if (lib == null) continue;
            long addr = f.getEntryPoint().getOffset();
            long size = sizeOf(f);
            boolean yes = !lib.equals("CRT") && size >= MIN_PATCH_BYTES && referencedFromOutsideXdk(f);
            if (!lib.equals("CRT") && size < MIN_PATCH_BYTES) tooSmall.add(hex8(addr) + " " + f.getName() + " (" + size + " bytes)");
            String ov = overrides.get(addr);
            if (ov != null) yes = ov.equals("yes");
            if (yes) redirected.add(addr);
            rows.add(String.join(",", hex8(addr), q(f.getName()), lib, callconv(f), yes ? "yes" : "no", prologue(f)));
        }
        writeCsv("xdk.csv", "address,name,library,callconv,redirect,prologue", rows);
        return redirected;
    }

    // ---- xdk_coverage.md ----------------------------------------------------

    static boolean isUnnamed(String name) {
        return name.startsWith("FUN_");
    }

    static boolean isPrefixed(String name) {
        return name.matches("^(xapi|d3d|dsound|xgraph|crt)__.*");
    }

    boolean callsKernel(Function f, long thunkLo, long thunkHi) {
        for (Instruction ins : currentProgram.getListing().getInstructions(f.getBody(), true)) {
            for (Reference r : ins.getReferencesFrom()) {
                long to = r.getToAddress().getOffset();
                if (to >= thunkLo && to < thunkHi) return true;
            }
        }
        return false;
    }

    boolean onlyXdkCallers(Function f) {
        int n = 0;
        for (Reference r : getReferencesTo(f.getEntryPoint())) {
            Function caller = getFunctionContaining(r.getFromAddress());
            if (caller == null) return false;
            String lib = libraryOf(caller);
            if (lib == null || lib.equals("CRT")) return false;
            n++;
        }
        return n > 0;
    }

    void exportCoverage(Set<Long> redirected) throws Exception {
        List<Function> all = new ArrayList<>();
        for (Function f : currentProgram.getFunctionManager().getFunctions(true)) if (!f.isExternal()) all.add(f);
        String[] libs = new String[all.size()];
        for (int i = 0; i < all.size(); i++) libs[i] = libraryOf(all.get(i));

        long thunkLo = thunkTableAddress();
        long thunkHi = thunkLo;
        while ((currentProgram.getMemory().getInt(toAddr(thunkHi)) & 0xFFFFFFFFL) != 0) thunkHi += 4;

        Map<String, int[]> counts = new TreeMap<>();   // library -> {total, named, prefixed, unnamed}
        List<String> inXdkSections = new ArrayList<>(), kernelCallers = new ArrayList<>(),
                xdkOnlyCallers = new ArrayList<>(), sandwiched = new ArrayList<>();
        for (int i = 0; i < all.size(); i++) {
            Function f = all.get(i);
            String name = f.getName();
            String sec = sectionOf(f.getEntryPoint());
            String desc = hex8(f.getEntryPoint().getOffset()) + " " + name;
            if (libs[i] != null) {
                int[] c = counts.computeIfAbsent(libs[i], k -> new int[4]);
                c[0]++;
                c[isUnnamed(name) ? 3 : isPrefixed(name) ? 2 : 1]++;
                if (isUnnamed(name) && XDK_SECTIONS.contains(sec)) inXdkSections.add(desc + " (" + sec + ")");
                continue;
            }
            if (!sec.equals(".text")) continue;
            if (callsKernel(f, thunkLo, thunkHi)) kernelCallers.add(desc);
            if (onlyXdkCallers(f)) xdkOnlyCallers.add(desc);
            int p = i - 1, n = i + 1;
            while (p >= 0 && (libs[p] == null || isUnnamed(all.get(p).getName()))) p--;
            while (n < all.size() && (libs[n] == null || isUnnamed(all.get(n).getName()))) n++;
            if (p >= 0 && n < all.size() && libs[p].equals(libs[n])
                    && f.getEntryPoint().subtract(all.get(p).getEntryPoint()) <= 0x2000
                    && all.get(n).getEntryPoint().subtract(f.getEntryPoint()) <= 0x2000) {
                sandwiched.add(desc + " (between " + all.get(p).getName() + " and " + all.get(n).getName() + ", " + libs[p] + ")");
            }
        }
        List<String> dynamicOutside = new ArrayList<>();
        for (long[] s : dynamicFsSites) {
            if (!redirected.contains(s[1])) dynamicOutside.add(hex8(s[0]) + " in function " + hex8(s[1]));
        }

        StringBuilder md = new StringBuilder();
        md.append("# XDK coverage\n\nGenerated by `tools/ghidra/ExportSymbols.java`; do not edit by hand.\n\n");
        md.append("| Library | Total | Named | Prefixed | Unnamed |\n|---|---|---|---|---|\n");
        for (Map.Entry<String, int[]> e : counts.entrySet()) {
            int[] c = e.getValue();
            md.append("| ").append(e.getKey()).append(" | ").append(c[0]).append(" | ").append(c[1])
              .append(" | ").append(c[2]).append(" | ").append(c[3]).append(" |\n");
        }
        section(md, "Unnamed functions in XDK sections",
                "XDK-internal helpers whose library is known from the section. They are only reached through "
                + "XDK entry points, which are redirected; any that are referenced from outside the XDK are "
                + "already redirect=yes and trap.", inXdkSections);
        section(md, "Unnamed .text functions that call kernel imports",
                "Candidates for XAPILIB/CRT code; game code rarely calls the kernel directly.", kernelCallers);
        section(md, "Unnamed .text functions called only from XDK functions", "Likely library internals.", xdkOnlyCallers);
        section(md, "Unnamed .text functions between two named functions of the same library",
                "Within 0x2000 bytes of both neighbors.", sandwiched);
        section(md, "Library functions too small to patch (run natively)", "Fewer than 5 bytes.", tooSmall);
        section(md, "Register-relative fs: accesses outside redirected functions",
                "The host refuses to start while this list is non-empty; each needs an investigation note in gap_notes.md.",
                dynamicOutside);
        section(md, "Header-page READ/WRITE references outside XDK",
                "Non-XDK code reading the XBE header page at 0x10000, which holds the host's PE header at runtime.",
                headerReadWriteRows);
        try (Writer w = Files.newBufferedWriter(new File(outDir, "xdk_coverage.md").toPath(), StandardCharsets.UTF_8)) {
            w.write(md.toString());
        }
    }

    static void section(StringBuilder md, String title, String note, List<String> items) {
        md.append("\n## ").append(title).append(" (").append(items.size()).append(")\n\n").append(note).append("\n\n");
        if (items.isEmpty()) md.append("_none_\n");
        for (String s : items) md.append("- ").append(s).append("\n");
    }
```

- [ ] **Step 4: Export again, validate, check determinism**

Repeat the Task 2 Step 5 MCP call, then run:
```bash
cd "/c/Users/jaylo/JSRF Decompilation" && python tools/validate_symbols.py symbols; echo "exit=$?"
```
Expected: `symbols OK` and `exit=0`.

Export into `C:\Users\jaylo\AppData\Local\Temp\jsrf-sym2`. That directory has no `redirect_overrides.csv`, so copy it there first:
```bash
cp "/c/Users/jaylo/JSRF Decompilation/symbols/redirect_overrides.csv" /c/Users/jaylo/AppData/Local/Temp/jsrf-sym2/
```
Then export there and run:
```bash
diff -r "/c/Users/jaylo/JSRF Decompilation/symbols" /c/Users/jaylo/AppData/Local/Temp/jsrf-sym2 && echo IDENTICAL
```
Expected: `IDENTICAL`.

- [ ] **Step 5: Read the coverage report**

Open `symbols/xdk_coverage.md` and note the counts in each list for Task 5. If `D3DDevice_Swap` or `DirectSoundCreate` failed the `redirect=yes` check, use `mcp__ghidra__get_xrefs_to` on them to see why before changing anything.

- [ ] **Step 6: Commit**

```bash
cd "/c/Users/jaylo/JSRF Decompilation" && git add tools symbols && git commit -m "Export XDK redirect table and coverage report

Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>"
```

## Task 5: Gap filling and final M0 exports

**Files:**
- Create: `symbols/gap_notes.md` (hand-written)
- Modify: the Ghidra program (function renames, saved), and every generated `symbols/*` file (re-exported)

**Interfaces:**
- Consumes: the `xdk_coverage.md` lists from Task 4.
- Produces: final committed `symbols/*` for M1. Later tasks treat these files as ground truth.

**Rules:**
- **Rename only when the evidence is clear.** A wrong prefix is worse than a missing one, because it changes redirect decisions.
- **Use the real XDK 4134 name only when certain:** an exact match of the API's shape and its callers.
- **Otherwise use the library prefix + Ghidra name:** `xapi__FUN_00148023`, `crt__FUN_0017C965`, and so on.
- **Rename a `.text` function only if** it appears in the "between two named functions of the same library" list **and** at least one of:
  - it is in the "call kernel imports" list,
  - it is in the "called only from XDK functions" list,
  - it is the XBE entry point `0x00148023`, which spec §4 identifies as XAPI startup.
- Do not touch functions in the XDK sections. The report's note covers them.

- [ ] **Step 1: Start the notes file**

`symbols/gap_notes.md`:
```markdown
# Gap-filling notes

Hand-maintained record of every rename made to fill XDK gaps (spec §12.1, deliverable 3).
Columns: address | old name | new name | evidence.

| Address | Old | New | Evidence |
|---|---|---|---|
```

- [ ] **Step 2: Rename the entry point**

Rename `0x00148023` (`FUN_00148023`) to `xapi__FUN_00148023` with `mcp__ghidra__rename_function_by_address` (`function_address`: `0x00148023`, `new_name`: `xapi__FUN_00148023`). Add this row to `gap_notes.md`:
```markdown
| 0x00148023 | FUN_00148023 | xapi__FUN_00148023 | XBE entry point; computes TLS index from the TLS directory and calls CreateThread (spec §4) |
```

- [ ] **Step 3: Work through the candidate list**

For each entry in "Unnamed .text functions between two named functions of the same library" that also appears in one of the other two `.text` lists:
1. Decompile it with `mcp__ghidra__decompile_function`, and check its callers with `mcp__ghidra__get_function_callers`.
2. If the code and callers match the neighbors' library, rename it to `<prefix>__FUN_XXXXXXXX`. The prefix is `xapi`, `crt`, `d3d`, `dsound` or `xgraph`, matching the neighbors' library from the report.
3. Add a row to `gap_notes.md`, with evidence such as "between XapiInitProcess and XMountUtilityDrive; calls NtCreateFile; callers XapiInitProcess".
4. If unsure, leave it alone and add a row with `New` = `(left as game)` and the reason.

- [ ] **Step 4: Save, re-export, iterate once**

1. Save the program with `mcp__ghidra__save_program`.
2. Re-export (Task 2 Step 5) and re-run the validator.
3. Renames change the lists: a renamed function can make its neighbors "sandwiched". Repeat Step 3 **once** for any new candidates, then save and re-export.

- [ ] **Step 5: Check the M0 acceptance criteria (spec §12.1)**

1. The validator prints `symbols OK`.
2. Determinism: re-export into `jsrf-sym2` (copy `redirect_overrides.csv` first) and `diff -r`. Expect `IDENTICAL`. `gap_notes.md` exists only in `symbols/`; copy it to `jsrf-sym2` before diffing, or use `diff -r -x gap_notes.md`.
3. In `xdk_coverage.md`, "Register-relative fs: accesses outside redirected functions" is `_none_`. Otherwise, add a `gap_notes.md` row for each site (address, function, disassembly from `fs_accesses.csv`, what it reads). **Stop and report to the user**, because M1's host will refuse to start until each is handled.
4. If the validator reports a `kpcr site ... uses a form the rewriter does not support`:
   - If the site is inside an XDK-section function (D3D/DSOUND/XGRPH/XPP), that function is internal and unreachable once its entry points are redirected. Add `<function_address>,yes,unsupported fs: form at <site>; XDK internal, traps if reached` to `redirect_overrides.csv` and re-export.
   - If the site is inside game or CRT code, **stop and report it to the user**. The rewriter needs a new form, which is a change to Task 11.
5. In `xdk_coverage.md`, check each row of "Header-page READ/WRITE references outside XDK". For each one, add a `gap_notes.md` row saying what it reads. These are needed for M2, and don't block M1.
6. Build and test:
```powershell
& "C:\Users\jaylo\JSRF Decompilation\scripts\build.ps1" -Preset win-x86-debug
& "C:\Users\jaylo\JSRF Decompilation\scripts\build.ps1" -Preset win-x64-debug
```
Expected: all tests pass in both.

- [ ] **Step 6: Commit**

```bash
cd "/c/Users/jaylo/JSRF Decompilation" && git add symbols && git commit -m "Fill XDK naming gaps and commit final M0 symbol exports

Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>"
```

---

# M1: Host boots to first trap

## Task 6: `libs/xkrnl` export table

**Files:**
- Create: `libs/xkrnl/CMakeLists.txt`, `libs/xkrnl/include/xkrnl/exports.h`, `libs/xkrnl/src/exports.cpp`, `tests/xkrnl/test_exports.cpp`
- Modify: root `CMakeLists.txt` (add `add_subdirectory(libs/xkrnl)` before `add_subdirectory(tests)`), `tests/CMakeLists.txt`

**Interfaces:**
- Produces (C++17, namespace `xkrnl`):
```cpp
enum class ExportKind : uint8_t { Function, Data };
enum class CallConv : uint8_t { Stdcall, Fastcall, Cdecl, None };
struct KernelExport { uint16_t ordinal; const char* name; ExportKind kind; CallConv conv; uint16_t data_size; };
struct ExportTable { const KernelExport* data; size_t size; };
ExportTable kernel_exports();                        // sorted by ordinal, 120 entries
const KernelExport* find_kernel_export(uint32_t ordinal);   // nullptr if not imported by JSRF
```

- [ ] **Step 1: Write the failing test**

`tests/xkrnl/test_exports.cpp`:
```cpp
#include <doctest/doctest.h>
#include <cstring>
#include <xkrnl/exports.h>

using namespace xkrnl;

TEST_CASE("kernel export table covers JSRF's 120 imports, sorted and unique") {
    const ExportTable t = kernel_exports();
    REQUIRE(t.size == 120);
    for (size_t i = 1; i < t.size; ++i) CHECK(t.data[i - 1].ordinal < t.data[i].ordinal);
}

TEST_CASE("find_kernel_export returns names, kinds and conventions") {
    const KernelExport* nt_close = find_kernel_export(187);
    REQUIRE(nt_close);
    CHECK(std::strcmp(nt_close->name, "NtClose") == 0);
    CHECK(nt_close->kind == ExportKind::Function);
    CHECK(nt_close->conv == CallConv::Stdcall);

    const KernelExport* tick = find_kernel_export(156);
    REQUIRE(tick);
    CHECK(std::strcmp(tick->name, "KeTickCount") == 0);
    CHECK(tick->kind == ExportKind::Data);
    CHECK(tick->data_size == 4);

    CHECK(find_kernel_export(160)->conv == CallConv::Fastcall);   // KfRaiseIrql
    CHECK(find_kernel_export(8)->conv == CallConv::Cdecl);        // DbgPrint
    CHECK(find_kernel_export(354)->data_size == 256);             // XboxAlternateSignatureKeys
    CHECK(find_kernel_export(5) == nullptr);                      // not imported by JSRF
    CHECK(find_kernel_export(9999) == nullptr);
}
```

Append to `tests/CMakeLists.txt`:
```cmake
target_sources(jsrf_tests PRIVATE xkrnl/test_exports.cpp)
target_link_libraries(jsrf_tests PRIVATE xkrnl)
```

- [ ] **Step 2: Run to verify it fails**

Run `scripts/build.ps1 -Preset win-x86-debug`. Expected: configure fails with `Cannot specify link libraries for target "jsrf_tests" which is not built by this project` or `xkrnl ... not found`, because the library doesn't exist yet.

- [ ] **Step 3: Implement**

`libs/xkrnl/CMakeLists.txt`:
```cmake
add_library(xkrnl STATIC src/exports.cpp)
target_include_directories(xkrnl PUBLIC include)
target_compile_features(xkrnl PUBLIC cxx_std_17)
```

Root `CMakeLists.txt`: add `add_subdirectory(libs/xkrnl)` on the line before `if(JSRF_BUILD_HOST)`.

`libs/xkrnl/include/xkrnl/exports.h`:
```cpp
#pragma once
// Metadata for the xboxkrnl.exe exports that JSRF's default.xbe imports (spec §4: 120 imports).
// Ordinals were decoded from the XBE's kernel thunk table at 0x001C3F60.
#include <cstddef>
#include <cstdint>

namespace xkrnl {

enum class ExportKind : uint8_t { Function, Data };
enum class CallConv : uint8_t { Stdcall, Fastcall, Cdecl, None };

struct KernelExport {
    uint16_t ordinal;
    const char* name;
    ExportKind kind;
    CallConv conv;       // None for data exports
    uint16_t data_size;  // bytes of storage for data exports; 0 for functions
};

struct ExportTable {
    const KernelExport* data;
    size_t size;
};

// All exports imported by JSRF, sorted by ordinal.
ExportTable kernel_exports();

// The export with this ordinal, or nullptr if JSRF does not import it.
const KernelExport* find_kernel_export(uint32_t ordinal);

}  // namespace xkrnl
```

`libs/xkrnl/src/exports.cpp`:
```cpp
#include "xkrnl/exports.h"

#include <algorithm>
#include <iterator>

namespace xkrnl {
namespace {

constexpr ExportKind F = ExportKind::Function;
constexpr ExportKind D = ExportKind::Data;
constexpr CallConv S = CallConv::Stdcall;
constexpr CallConv Fc = CallConv::Fastcall;
constexpr CallConv C = CallConv::Cdecl;
constexpr CallConv X = CallConv::None;

// Data sizes: OBJECT_TYPE 0x1C, XBOX_HARDWARE_INFO 8, keys 16 (alternate keys 16 x 16), pointers/ULONGs 4.
constexpr KernelExport kExports[] = {
    {1, "AvGetSavedDataAddress", F, S, 0},
    {2, "AvSendTVEncoderOption", F, S, 0},
    {3, "AvSetDisplayMode", F, S, 0},
    {4, "AvSetSavedDataAddress", F, S, 0},
    {8, "DbgPrint", F, C, 0},
    {14, "ExAllocatePool", F, S, 0},
    {15, "ExAllocatePoolWithTag", F, S, 0},
    {16, "ExEventObjectType", D, X, 0x1C},
    {17, "ExFreePool", F, S, 0},
    {23, "ExQueryPoolBlockSize", F, S, 0},
    {24, "ExQueryNonVolatileSetting", F, S, 0},
    {40, "HalDiskCachePartitionCount", D, X, 4},
    {44, "HalGetInterruptVector", F, S, 0},
    {46, "HalReadWritePCISpace", F, S, 0},
    {47, "HalRegisterShutdownNotification", F, S, 0},
    {49, "HalReturnToFirmware", F, S, 0},
    {65, "IoCreateDevice", F, S, 0},
    {67, "IoCreateSymbolicLink", F, S, 0},
    {69, "IoDeleteSymbolicLink", F, S, 0},
    {74, "IoInvalidDeviceRequest", F, S, 0},
    {81, "IoStartNextPacket", F, S, 0},
    {83, "IoStartPacket", F, S, 0},
    {87, "IofCompleteRequest", F, Fc, 0},
    {91, "IoDismountVolumeByName", F, S, 0},
    {95, "KeBugCheck", F, S, 0},
    {97, "KeCancelTimer", F, S, 0},
    {98, "KeConnectInterrupt", F, S, 0},
    {99, "KeDelayExecutionThread", F, S, 0},
    {100, "KeDisconnectInterrupt", F, S, 0},
    {107, "KeInitializeDpc", F, S, 0},
    {109, "KeInitializeInterrupt", F, S, 0},
    {113, "KeInitializeTimerEx", F, S, 0},
    {119, "KeInsertQueueDpc", F, S, 0},
    {124, "KeQueryBasePriorityThread", F, S, 0},
    {125, "KeQueryInterruptTime", F, S, 0},
    {128, "KeQuerySystemTime", F, S, 0},
    {129, "KeRaiseIrqlToDpcLevel", F, S, 0},
    {137, "KeRemoveQueueDpc", F, S, 0},
    {139, "KeRestoreFloatingPointState", F, S, 0},
    {142, "KeSaveFloatingPointState", F, S, 0},
    {143, "KeSetBasePriorityThread", F, S, 0},
    {144, "KeSetDisableBoostThread", F, S, 0},
    {145, "KeSetEvent", F, S, 0},
    {149, "KeSetTimer", F, S, 0},
    {151, "KeStallExecutionProcessor", F, S, 0},
    {153, "KeSynchronizeExecution", F, S, 0},
    {156, "KeTickCount", D, X, 4},
    {159, "KeWaitForSingleObject", F, S, 0},
    {160, "KfRaiseIrql", F, Fc, 0},
    {161, "KfLowerIrql", F, Fc, 0},
    {164, "LaunchDataPage", D, X, 4},
    {165, "MmAllocateContiguousMemory", F, S, 0},
    {166, "MmAllocateContiguousMemoryEx", F, S, 0},
    {167, "MmAllocateSystemMemory", F, S, 0},
    {168, "MmClaimGpuInstanceMemory", F, S, 0},
    {171, "MmFreeContiguousMemory", F, S, 0},
    {172, "MmFreeSystemMemory", F, S, 0},
    {173, "MmGetPhysicalAddress", F, S, 0},
    {175, "MmLockUnlockBufferPages", F, S, 0},
    {176, "MmLockUnlockPhysicalPage", F, S, 0},
    {178, "MmPersistContiguousMemory", F, S, 0},
    {179, "MmQueryAddressProtect", F, S, 0},
    {180, "MmQueryAllocationSize", F, S, 0},
    {182, "MmSetAddressProtect", F, S, 0},
    {184, "NtAllocateVirtualMemory", F, S, 0},
    {186, "NtClearEvent", F, S, 0},
    {187, "NtClose", F, S, 0},
    {189, "NtCreateEvent", F, S, 0},
    {190, "NtCreateFile", F, S, 0},
    {196, "NtDeviceIoControlFile", F, S, 0},
    {198, "NtFlushBuffersFile", F, S, 0},
    {199, "NtFreeVirtualMemory", F, S, 0},
    {200, "NtFsControlFile", F, S, 0},
    {202, "NtOpenFile", F, S, 0},
    {203, "NtOpenSymbolicLinkObject", F, S, 0},
    {204, "NtProtectVirtualMemory", F, S, 0},
    {207, "NtQueryDirectoryFile", F, S, 0},
    {211, "NtQueryInformationFile", F, S, 0},
    {215, "NtQuerySymbolicLinkObject", F, S, 0},
    {217, "NtQueryVirtualMemory", F, S, 0},
    {218, "NtQueryVolumeInformationFile", F, S, 0},
    {219, "NtReadFile", F, S, 0},
    {224, "NtResumeThread", F, S, 0},
    {225, "NtSetEvent", F, S, 0},
    {226, "NtSetInformationFile", F, S, 0},
    {231, "NtSuspendThread", F, S, 0},
    {232, "NtUserIoApcDispatcher", F, S, 0},
    {233, "NtWaitForSingleObject", F, S, 0},
    {234, "NtWaitForSingleObjectEx", F, S, 0},
    {235, "NtWaitForMultipleObjectsEx", F, S, 0},
    {236, "NtWriteFile", F, S, 0},
    {246, "ObReferenceObjectByHandle", F, S, 0},
    {250, "ObfDereferenceObject", F, Fc, 0},
    {255, "PsCreateSystemThreadEx", F, S, 0},
    {258, "PsTerminateSystemThread", F, S, 0},
    {259, "PsThreadObjectType", D, X, 0x1C},
    {269, "RtlCompareMemoryUlong", F, S, 0},
    {277, "RtlEnterCriticalSection", F, S, 0},
    {279, "RtlEqualString", F, S, 0},
    {289, "RtlInitAnsiString", F, S, 0},
    {291, "RtlInitializeCriticalSection", F, S, 0},
    {294, "RtlLeaveCriticalSection", F, S, 0},
    {301, "RtlNtStatusToDosError", F, S, 0},
    {302, "RtlRaiseException", F, S, 0},
    {304, "RtlTimeFieldsToTime", F, S, 0},
    {305, "RtlTimeToTimeFields", F, S, 0},
    {312, "RtlUnwind", F, S, 0},
    {322, "XboxHardwareInfo", D, X, 8},
    {323, "XboxHDKey", D, X, 16},
    {325, "XboxSignatureKey", D, X, 16},
    {327, "XeLoadSection", F, S, 0},
    {328, "XeUnloadSection", F, S, 0},
    {335, "XcSHAInit", F, S, 0},
    {336, "XcSHAUpdate", F, S, 0},
    {337, "XcSHAFinal", F, S, 0},
    {354, "XboxAlternateSignatureKeys", D, X, 256},
    {356, "HalBootSMCVideoMode", D, X, 4},
    {358, "HalIsResetOrShutdownPending", F, S, 0},
    {359, "IoMarkIrpMustComplete", F, S, 0},
    {360, "HalInitiateShutdown", F, S, 0},
};

}  // namespace

ExportTable kernel_exports() {
    return {kExports, std::size(kExports)};
}

const KernelExport* find_kernel_export(uint32_t ordinal) {
    const KernelExport* end = kExports + std::size(kExports);
    const KernelExport* it = std::lower_bound(kExports, end, ordinal,
        [](const KernelExport& e, uint32_t o) { return e.ordinal < o; });
    return (it != end && it->ordinal == ordinal) ? it : nullptr;
}

}  // namespace xkrnl
```

- [ ] **Step 4: Run tests to verify they pass**

Run `scripts/build.ps1 -Preset win-x86-debug`, then `-Preset win-x64-debug`. Expected: all tests pass in both.

- [ ] **Step 5: Commit**

```bash
cd "/c/Users/jaylo/JSRF Decompilation" && git add libs tests CMakeLists.txt && git commit -m "Add xkrnl export table for JSRF's 120 kernel imports

Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>"
```

## Task 7: XBE parser (`host/xbe`) and host core library

**Files:**
- Create: `host/util/file.h`, `host/util/file.cpp`, `host/xbe/xbe.h`, `host/xbe/xbe.cpp`, `tests/host/xbe_builder.h`, `tests/host/test_xbe.cpp`
- Modify: `host/CMakeLists.txt` (replace its contents), `tests/CMakeLists.txt`

**Interfaces:**
- Produces (namespace `host`):
```cpp
bool read_file(const std::filesystem::path&, std::vector<uint8_t>& out, std::string& err);
bool read_text_file(const std::filesystem::path&, std::string& out, std::string& err);
```
- Produces (namespace `host::xbe`), with the XBE layout from spec §4:
```cpp
constexpr uint32_t kMagic = 0x48454258;  // "XBEH"
constexpr uint32_t kEntryKeyRetail = 0xA8FC57AB, kEntryKeyDebug = 0x94859D4B;
constexpr uint32_t kThunkKeyRetail = 0x5B6D40B6, kThunkKeyDebug = 0xEFB1F152;
constexpr uint32_t kSectionWritable = 0x1, kSectionPreload = 0x2, kSectionExecutable = 0x4;
constexpr uint32_t kSectionHeaderSize = 0x38;
struct Section { std::string name; uint32_t flags, virtual_address, virtual_size, raw_address, raw_size; };
struct LibraryVersion { std::string name; uint16_t major, minor, build, flags; };
struct Tls { uint32_t raw_start, raw_end, index_address, callback_address, zero_fill, characteristics; };
struct Certificate { uint32_t title_id; std::u16string title_name; uint32_t allowed_media, region, ratings, disk_number, version; };
struct Image {
  uint32_t base, size_of_headers, size_of_image, cert_address, stack_size, tls_address;
  uint32_t entry_point, kernel_thunk_address; bool debug_keys;
  Certificate cert; std::vector<Section> sections; std::vector<LibraryVersion> libraries; std::optional<Tls> tls;
  std::span<const uint8_t> file;   // the parsed buffer; the caller keeps it alive
  std::span<const uint8_t> bytes_at(uint32_t va, uint32_t len) const;
  const Section* section_containing(uint32_t va) const;
};
bool parse(std::span<const uint8_t> file, Image& out, std::string& err);
int32_t tls_index(const Tls&);        // -((align16(raw + zerofill)) + 4) / 4
uint32_t tls_block_size(const Tls&);  // align16(raw + zerofill) + 4
```
- Produces: the CMake target `jsrf_host_core` (static library, PUBLIC include dir `host/`, links `xkrnl`). Later tasks add their sources with `target_sources(jsrf_host_core PRIVATE ...)`.

- [ ] **Step 1: Write the test builder and failing tests**

`tests/host/xbe_builder.h`:
```cpp
#pragma once
// Builds a small synthetic XBE in memory for parser/loader tests.
// Headers at file 0x0..0x1000 (VA 0x10000); one section ".text" at file 0x1000 (VA 0x11000).
#include <cstdint>
#include <cstring>
#include <vector>

#include "xbe/xbe.h"

struct XbeBuilder {
    bool debug_keys = false;
    uint32_t section_virtual_size = 0x100;
    uint32_t section_raw_size = 0x100;
    uint32_t entry = 0x00011010;
    uint32_t thunk = 0x00011040;
    uint32_t tls_dir = 0x00011080;

    std::vector<uint8_t> build() const {
        using namespace host::xbe;
        std::vector<uint8_t> f(0x1000 + section_raw_size, 0);
        auto w32 = [&](size_t off, uint32_t v) { std::memcpy(&f[off], &v, 4); };
        auto w16 = [&](size_t off, uint16_t v) { std::memcpy(&f[off], &v, 2); };
        w32(0x000, kMagic);
        w32(0x104, 0x00010000);  // base
        w32(0x108, 0x1000);      // size of headers
        w32(0x10C, 0x2000);      // size of image
        w32(0x118, 0x00010200);  // certificate
        w32(0x11C, 1);           // section count
        w32(0x120, 0x00010300);  // section headers
        w32(0x128, entry ^ (debug_keys ? kEntryKeyDebug : kEntryKeyRetail));
        w32(0x12C, tls_dir);
        w32(0x130, 0x00010000);  // stack size
        w32(0x158, thunk ^ (debug_keys ? kThunkKeyDebug : kThunkKeyRetail));
        w32(0x160, 1);           // library count
        w32(0x164, 0x00010400);  // library versions
        // Certificate (file 0x200).
        w32(0x200 + 0x08, 0x4553000A);
        const char16_t title[] = u"JSRF";
        for (size_t i = 0; i < 4; ++i) w16(0x200 + 0x0C + 2 * i, uint16_t(title[i]));
        w32(0x200 + 0x9C, 2);    // allowed media
        w32(0x200 + 0xA0, 1);    // region
        w32(0x200 + 0xAC, 1);    // version
        // Section header (file 0x300), name (file 0x500).
        w32(0x300 + 0x00, kSectionPreload | kSectionExecutable);
        w32(0x300 + 0x04, 0x00011000);
        w32(0x300 + 0x08, section_virtual_size);
        w32(0x300 + 0x0C, 0x1000);
        w32(0x300 + 0x10, section_raw_size);
        w32(0x300 + 0x14, 0x00010500);
        std::memcpy(&f[0x500], ".text", 6);
        // Library version (file 0x400): XAPILIB 1.0.4134, flags 0x4001.
        std::memcpy(&f[0x400], "XAPILIB", 8);
        w16(0x408, 1);
        w16(0x40A, 0);
        w16(0x40C, 4134);
        w16(0x40E, 0x4001);
        // Section raw data: a byte pattern, then the thunk table and the TLS directory.
        for (uint32_t i = 0; i < section_raw_size; ++i) f[0x1000 + i] = uint8_t(i * 7 + 1);
        const uint32_t th = 0x1000 + (thunk - 0x11000);
        w32(th + 0, 0x800000BB);  // NtClose
        w32(th + 4, 0x8000009C);  // KeTickCount
        w32(th + 8, 0);
        const uint32_t t = 0x1000 + (tls_dir - 0x11000);
        w32(t + 0x00, 0);           // raw start
        w32(t + 0x04, 0);           // raw end
        w32(t + 0x08, 0x00011090);  // index address
        w32(t + 0x0C, 0);           // callbacks
        w32(t + 0x10, 0x0C);        // zero fill
        w32(t + 0x14, 0);           // characteristics
        return f;
    }
};
```

`tests/host/test_xbe.cpp`:
```cpp
#include <doctest/doctest.h>
#include <cstdlib>
#include <cstring>

#include "util/file.h"
#include "xbe/xbe.h"
#include "xbe_builder.h"

using namespace host::xbe;

static uint32_t u32(std::span<const uint8_t> s) {
    uint32_t v = 0;
    std::memcpy(&v, s.data(), 4);
    return v;
}

TEST_CASE("parse reads header, certificate, sections, libraries and TLS") {
    const auto file = XbeBuilder{}.build();
    Image img;
    std::string err;
    REQUIRE_MESSAGE(parse(file, img, err), err);
    CHECK(img.base == 0x10000);
    CHECK(img.entry_point == 0x11010);
    CHECK(img.kernel_thunk_address == 0x11040);
    CHECK_FALSE(img.debug_keys);
    CHECK(img.stack_size == 0x10000);
    CHECK(img.cert.title_id == 0x4553000A);
    CHECK(img.cert.version == 1);
    CHECK(img.cert.region == 1);
    CHECK(img.cert.title_name == u"JSRF");
    REQUIRE(img.sections.size() == 1);
    CHECK(img.sections[0].name == ".text");
    CHECK(img.sections[0].virtual_address == 0x11000);
    REQUIRE(img.libraries.size() == 1);
    CHECK(img.libraries[0].name == "XAPILIB");
    CHECK(img.libraries[0].build == 4134);
    REQUIRE(img.tls.has_value());
    CHECK(img.tls->index_address == 0x11090);
    CHECK(img.tls->zero_fill == 0x0C);
}

TEST_CASE("parse falls back to the debug XOR keys") {
    XbeBuilder b;
    b.debug_keys = true;
    const auto file = b.build();
    Image img;
    std::string err;
    REQUIRE_MESSAGE(parse(file, img, err), err);
    CHECK(img.debug_keys);
    CHECK(img.entry_point == 0x11010);
    CHECK(img.kernel_thunk_address == 0x11040);
}

TEST_CASE("parse rejects malformed input") {
    Image img;
    std::string err;
    auto bad_magic = XbeBuilder{}.build();
    bad_magic[0] = 0;
    CHECK_FALSE(parse(bad_magic, img, err));
    CHECK(err.find("magic") != std::string::npos);

    auto truncated = XbeBuilder{}.build();
    truncated.resize(0x100);
    CHECK_FALSE(parse(truncated, img, err));

    XbeBuilder b;
    b.entry = 0x00050000;  // not inside any section with either key
    CHECK_FALSE(parse(b.build(), img, err));
    CHECK(err.find("entry point") != std::string::npos);
}

TEST_CASE("bytes_at maps header and section addresses") {
    const auto file = XbeBuilder{}.build();
    Image img;
    std::string err;
    REQUIRE(parse(file, img, err));
    CHECK(u32(img.bytes_at(0x10118, 4)) == 0x10200);       // header field
    CHECK(u32(img.bytes_at(0x11040, 4)) == 0x800000BB);    // section data
    CHECK(img.bytes_at(0x11100, 1).empty());               // past the section's raw data
    CHECK(img.bytes_at(0x9000, 1).empty());                // below the image
}

TEST_CASE("TLS index and block size follow the XBE startup formula") {
    const Tls jsrf{0, 0, 0, 0, 0x0C, 0};
    CHECK(tls_index(jsrf) == -5);
    CHECK(tls_block_size(jsrf) == 0x14);
    const Tls other{0x1000, 0x1010, 0, 0, 0x10, 0};  // 0x20 bytes of data
    CHECK(tls_index(other) == -9);
    CHECK(tls_block_size(other) == 0x24);
}

TEST_CASE("real default.xbe matches the spec facts") {
    const char* path = std::getenv("JSRF_XBE");
    if (!path) {
        MESSAGE("JSRF_XBE not set; skipping");
        return;
    }
    std::vector<uint8_t> file;
    std::string err;
    REQUIRE_MESSAGE(host::read_file(path, file, err), err);
    Image img;
    REQUIRE_MESSAGE(parse(file, img, err), err);
    CHECK(img.base == 0x10000);
    CHECK(img.entry_point == 0x00148023);
    CHECK(img.kernel_thunk_address == 0x001C3F60);
    CHECK_FALSE(img.debug_keys);
    CHECK(img.sections.size() == 11);
    CHECK(img.cert.title_id == 0x5345000A);
    CHECK(img.cert.version == 1);
    CHECK(img.cert.region == 1);
    CHECK(img.cert.title_name == u"Jet Set Radio Future");
    REQUIRE(img.libraries.size() == 7);
    for (const auto& lib : img.libraries) CHECK(lib.build == 4134);
    REQUIRE(img.tls.has_value());
    CHECK(img.tls->index_address == 0x00264850);
    CHECK(img.tls->zero_fill == 0x0C);
    CHECK(tls_index(*img.tls) == -5);
}
```

Replace `host/CMakeLists.txt` with:
```cmake
add_library(jsrf_host_core STATIC util/file.cpp xbe/xbe.cpp)
target_include_directories(jsrf_host_core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_features(jsrf_host_core PUBLIC cxx_std_20)
target_link_libraries(jsrf_host_core PUBLIC xkrnl)

add_executable(jsrf main.cpp)
target_link_libraries(jsrf PRIVATE jsrf_host_core)
add_test(NAME host_runs COMMAND jsrf)
```

Append to `tests/CMakeLists.txt`:
```cmake
if(JSRF_BUILD_HOST)
  target_sources(jsrf_tests PRIVATE host/test_xbe.cpp)
  target_link_libraries(jsrf_tests PRIVATE jsrf_host_core)
  target_include_directories(jsrf_tests PRIVATE host)
endif()
```

- [ ] **Step 2: Run to verify it fails**

Run `scripts/build.ps1 -Preset win-x86-debug`. Expected: the build fails because `util/file.cpp`, `xbe/xbe.cpp` and their headers don't exist.

- [ ] **Step 3: Implement**

`host/util/file.h`:
```cpp
#pragma once
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace host {

// Reads a whole file into memory. On failure returns false and sets err.
bool read_file(const std::filesystem::path& path, std::vector<uint8_t>& out, std::string& err);
bool read_text_file(const std::filesystem::path& path, std::string& out, std::string& err);

}  // namespace host
```

`host/util/file.cpp`:
```cpp
#include "util/file.h"

#include <fstream>
#include <iterator>

namespace host {

bool read_file(const std::filesystem::path& path, std::vector<uint8_t>& out, std::string& err) {
    std::ifstream f(path, std::ios::binary);
    if (!f) {
        err = "cannot open " + path.string();
        return false;
    }
    out.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
    return true;
}

bool read_text_file(const std::filesystem::path& path, std::string& out, std::string& err) {
    std::ifstream f(path, std::ios::binary);
    if (!f) {
        err = "cannot open " + path.string();
        return false;
    }
    out.assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
    return true;
}

}  // namespace host
```

`host/xbe/xbe.h`:
```cpp
#pragma once
// Parser for Xbox executables (XBE). Field offsets: spec §4 and the XBE header layout.
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace host::xbe {

constexpr uint32_t kMagic = 0x48454258;  // "XBEH"
constexpr uint32_t kEntryKeyRetail = 0xA8FC57AB;
constexpr uint32_t kEntryKeyDebug = 0x94859D4B;
constexpr uint32_t kThunkKeyRetail = 0x5B6D40B6;
constexpr uint32_t kThunkKeyDebug = 0xEFB1F152;
constexpr uint32_t kSectionWritable = 0x1;
constexpr uint32_t kSectionPreload = 0x2;
constexpr uint32_t kSectionExecutable = 0x4;
constexpr uint32_t kSectionHeaderSize = 0x38;

struct Section {
    std::string name;
    uint32_t flags = 0, virtual_address = 0, virtual_size = 0, raw_address = 0, raw_size = 0;
};

struct LibraryVersion {
    std::string name;
    uint16_t major = 0, minor = 0, build = 0, flags = 0;
};

struct Tls {
    uint32_t raw_start, raw_end, index_address, callback_address, zero_fill, characteristics;
};

struct Certificate {
    uint32_t title_id = 0;
    std::u16string title_name;
    uint32_t allowed_media = 0, region = 0, ratings = 0, disk_number = 0, version = 0;
};

struct Image {
    uint32_t base = 0, size_of_headers = 0, size_of_image = 0, cert_address = 0, stack_size = 0, tls_address = 0;
    uint32_t entry_point = 0, kernel_thunk_address = 0;
    bool debug_keys = false;
    Certificate cert;
    std::vector<Section> sections;
    std::vector<LibraryVersion> libraries;
    std::optional<Tls> tls;
    std::span<const uint8_t> file;  // the parsed buffer; the caller keeps it alive

    // File bytes backing [va, va+len) in the headers or a section's raw data; empty if not file-backed.
    std::span<const uint8_t> bytes_at(uint32_t va, uint32_t len) const;
    // The section whose [virtual_address, virtual_address + virtual_size) contains va, or nullptr.
    const Section* section_containing(uint32_t va) const;
};

// Parses an XBE. On failure returns false and sets err.
bool parse(std::span<const uint8_t> file, Image& out, std::string& err);

// TLS index the XBE startup code computes and stores at Tls::index_address (negative).
int32_t tls_index(const Tls& tls);
// Bytes of per-thread TLS storage: align16(raw size + zero fill) + 4.
uint32_t tls_block_size(const Tls& tls);

}  // namespace host::xbe
```

`host/xbe/xbe.cpp`:
```cpp
#include "xbe/xbe.h"

#include <cstring>

namespace host::xbe {
namespace {

bool rd32(std::span<const uint8_t> f, uint64_t off, uint32_t& v) {
    if (off + 4 > f.size()) return false;
    std::memcpy(&v, f.data() + off, 4);
    return true;
}

bool rd16(std::span<const uint8_t> f, uint64_t off, uint16_t& v) {
    if (off + 2 > f.size()) return false;
    std::memcpy(&v, f.data() + off, 2);
    return true;
}

}  // namespace

std::span<const uint8_t> Image::bytes_at(uint32_t va, uint32_t len) const {
    if (va >= base && uint64_t(va - base) + len <= size_of_headers) {
        const uint64_t off = va - base;
        if (off + len <= file.size()) return file.subspan(size_t(off), len);
        return {};
    }
    for (const Section& s : sections) {
        if (va >= s.virtual_address && uint64_t(va) + len <= uint64_t(s.virtual_address) + s.raw_size) {
            const uint64_t off = uint64_t(s.raw_address) + (va - s.virtual_address);
            if (off + len <= file.size()) return file.subspan(size_t(off), len);
        }
    }
    return {};
}

const Section* Image::section_containing(uint32_t va) const {
    for (const Section& s : sections) {
        if (va >= s.virtual_address && uint64_t(va) < uint64_t(s.virtual_address) + s.virtual_size) return &s;
    }
    return nullptr;
}

bool parse(std::span<const uint8_t> f, Image& img, std::string& err) {
    img = Image{};
    img.file = f;
    uint32_t magic = 0;
    if (!rd32(f, 0, magic) || magic != kMagic) {
        err = "not an XBE (bad magic)";
        return false;
    }
    if (f.size() < 0x178) {
        err = "XBE header truncated";
        return false;
    }
    uint32_t enc_entry = 0, enc_thunk = 0, num_sections = 0, section_headers = 0, num_libs = 0, libs_addr = 0;
    rd32(f, 0x104, img.base);
    rd32(f, 0x108, img.size_of_headers);
    rd32(f, 0x10C, img.size_of_image);
    rd32(f, 0x118, img.cert_address);
    rd32(f, 0x11C, num_sections);
    rd32(f, 0x120, section_headers);
    rd32(f, 0x128, enc_entry);
    rd32(f, 0x12C, img.tls_address);
    rd32(f, 0x130, img.stack_size);
    rd32(f, 0x158, enc_thunk);
    rd32(f, 0x160, num_libs);
    rd32(f, 0x164, libs_addr);
    if (img.size_of_headers > f.size()) {
        err = "XBE header size exceeds file size";
        return false;
    }
    auto hdr_off = [&](uint32_t va, uint32_t len, uint64_t& off) {
        if (va < img.base) return false;
        off = va - img.base;
        return off + len <= img.size_of_headers;
    };

    for (uint32_t i = 0; i < num_sections; ++i) {
        uint64_t off = 0;
        if (!hdr_off(section_headers + i * kSectionHeaderSize, kSectionHeaderSize, off)) {
            err = "section header out of range";
            return false;
        }
        Section s;
        uint32_t name_va = 0;
        rd32(f, off + 0x00, s.flags);
        rd32(f, off + 0x04, s.virtual_address);
        rd32(f, off + 0x08, s.virtual_size);
        rd32(f, off + 0x0C, s.raw_address);
        rd32(f, off + 0x10, s.raw_size);
        rd32(f, off + 0x14, name_va);
        uint64_t name_off = 0;
        if (hdr_off(name_va, 1, name_off)) {
            while (name_off < img.size_of_headers && f[size_t(name_off)] != 0 && s.name.size() < 64) {
                s.name.push_back(char(f[size_t(name_off++)]));
            }
        }
        if (uint64_t(s.raw_address) + s.raw_size > f.size()) {
            err = "section " + s.name + " raw data out of range";
            return false;
        }
        img.sections.push_back(std::move(s));
    }

    uint64_t c = 0;
    if (!hdr_off(img.cert_address, 0xB0, c)) {
        err = "certificate out of range";
        return false;
    }
    rd32(f, c + 0x08, img.cert.title_id);
    for (int i = 0; i < 40; ++i) {
        uint16_t ch = 0;
        rd16(f, c + 0x0C + 2 * i, ch);
        if (ch == 0) break;
        img.cert.title_name.push_back(char16_t(ch));
    }
    rd32(f, c + 0x9C, img.cert.allowed_media);
    rd32(f, c + 0xA0, img.cert.region);
    rd32(f, c + 0xA4, img.cert.ratings);
    rd32(f, c + 0xA8, img.cert.disk_number);
    rd32(f, c + 0xAC, img.cert.version);

    for (uint32_t i = 0; i < num_libs; ++i) {
        uint64_t off = 0;
        if (!hdr_off(libs_addr + i * 16, 16, off)) {
            err = "library version table out of range";
            return false;
        }
        LibraryVersion lib;
        for (int k = 0; k < 8 && f[size_t(off + k)] != 0; ++k) lib.name.push_back(char(f[size_t(off + k)]));
        rd16(f, off + 8, lib.major);
        rd16(f, off + 10, lib.minor);
        rd16(f, off + 12, lib.build);
        rd16(f, off + 14, lib.flags);
        img.libraries.push_back(std::move(lib));
    }

    auto executable = [&](uint32_t va) {
        const Section* s = img.section_containing(va);
        return s && (s->flags & kSectionExecutable);
    };
    if (executable(enc_entry ^ kEntryKeyRetail)) {
        img.entry_point = enc_entry ^ kEntryKeyRetail;
        img.kernel_thunk_address = enc_thunk ^ kThunkKeyRetail;
    } else if (executable(enc_entry ^ kEntryKeyDebug)) {
        img.entry_point = enc_entry ^ kEntryKeyDebug;
        img.kernel_thunk_address = enc_thunk ^ kThunkKeyDebug;
        img.debug_keys = true;
    } else {
        err = "entry point does not decode to an executable section with the retail or debug key";
        return false;
    }
    if (!img.section_containing(img.kernel_thunk_address)) {
        err = "kernel thunk table is not inside any section";
        return false;
    }

    if (img.tls_address != 0) {
        const auto t = img.bytes_at(img.tls_address, 24);
        if (t.size() != 24) {
            err = "TLS directory is not file-backed";
            return false;
        }
        Tls tls{};
        std::memcpy(&tls, t.data(), 24);
        img.tls = tls;
    }
    return true;
}

int32_t tls_index(const Tls& t) {
    const uint32_t aligned = ((t.raw_end - t.raw_start) + t.zero_fill + 15) & ~15u;
    return -int32_t((aligned + 4) / 4);
}

uint32_t tls_block_size(const Tls& t) {
    return (((t.raw_end - t.raw_start) + t.zero_fill + 15) & ~15u) + 4;
}

}  // namespace host::xbe
```

- [ ] **Step 4: Run tests to verify they pass**

Run:
```powershell
& "C:\Users\jaylo\JSRF Decompilation\scripts\build.ps1" -Preset win-x86-debug -Xbe "C:\Users\jaylo\Desktop\JSRF - Jet Set Radio Future (USA).xiso\default.xbe"
```
Expected: all tests pass, including "real default.xbe matches the spec facts" (it runs because `-Xbe` sets `JSRF_XBE`). Also run `-Preset win-x64-debug`, which shouldn't build the host tests, and expect it to pass.

- [ ] **Step 5: Commit**

```bash
cd "/c/Users/jaylo/JSRF Decompilation" && git add host tests && git commit -m "Add XBE parser and host core library

Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>"
```

## Task 8: CSV parser and `SymbolDb` (`host/symbols`)

**Files:**
- Create: `host/symbols/csv.h`, `host/symbols/csv.cpp`, `host/symbols/symbol_db.h`, `host/symbols/symbol_db.cpp`, `tests/host/test_csv.cpp`, `tests/host/test_symbol_db.cpp`
- Modify: `host/CMakeLists.txt`, `tests/CMakeLists.txt`

**Interfaces:**
- Consumes: `host::read_text_file` (Task 7), `xkrnl::find_kernel_export` (Task 6, test only), and the CSV formats from Tasks 2–4.
- Produces (namespace `host::symbols`):
```cpp
struct CsvTable { std::vector<std::string> header; std::vector<std::vector<std::string>> rows; int col(std::string_view) const; };
bool parse_csv(std::string_view text, CsvTable& out, std::string& err);
bool load_csv(const std::filesystem::path&, CsvTable& out, std::string& err);
std::optional<uint32_t> parse_u32(std::string_view);           // "0x1A" hex or "26" decimal, whole string
bool parse_hex_bytes(std::string_view, std::vector<uint8_t>& out);   // "64A1" -> {0x64, 0xA1}
std::string hex8(uint32_t);                                      // "0x0018E930"

struct FunctionSym { uint32_t address = 0, size = 0; std::string name, section, origin; };
struct XdkSym { uint32_t address = 0; std::string name, library, callconv; bool redirect = false; std::vector<uint8_t> prologue; };
struct FsAccess { uint32_t address = 0, length = 0; std::vector<uint8_t> bytes; int64_t fs_offset = -1;
                  uint32_t function_address = 0; std::string function, cls; };
struct KernelImport { uint32_t slot = 0, thunk_address = 0, ordinal = 0; std::string name; };
class SymbolDb {
 public:
  bool load(const std::filesystem::path& dir, std::string& err);
  void add_function(FunctionSym f);
  const FunctionSym* function_containing(uint32_t addr) const;
  std::string describe(uint32_t addr) const;   // "name", "name+0x41", or "0x%08X"
  const std::vector<FunctionSym>& functions() const;
  const std::vector<XdkSym>& xdk() const;
  const std::vector<FsAccess>& fs_accesses() const;
  const std::vector<KernelImport>& kernel_imports() const;
};
```

- [ ] **Step 1: Write the failing tests**

`tests/host/test_csv.cpp`:
```cpp
#include <doctest/doctest.h>

#include "symbols/csv.h"

using namespace host::symbols;

TEST_CASE("parse_csv handles quotes, escaped quotes, CRLF and empty fields") {
    CsvTable t;
    std::string err;
    REQUIRE_MESSAGE(parse_csv("a,b,c\r\n1,\"x,y\",\r\n2,\"say \"\"hi\"\"\",z\n", t, err), err);
    REQUIRE(t.header == std::vector<std::string>{"a", "b", "c"});
    REQUIRE(t.rows.size() == 2);
    CHECK(t.rows[0] == std::vector<std::string>{"1", "x,y", ""});
    CHECK(t.rows[1] == std::vector<std::string>{"2", "say \"hi\"", "z"});
    CHECK(t.col("b") == 1);
    CHECK(t.col("nope") == -1);
}

TEST_CASE("parse_csv rejects ragged rows and unterminated quotes") {
    CsvTable t;
    std::string err;
    CHECK_FALSE(parse_csv("a,b\n1\n", t, err));
    CHECK(err.find("fields") != std::string::npos);
    CHECK_FALSE(parse_csv("a\n\"open\n", t, err));
}

TEST_CASE("number and hex helpers") {
    CHECK(parse_u32("0x0018E930") == 0x0018E930u);
    CHECK(parse_u32("187") == 187u);
    CHECK_FALSE(parse_u32("0x").has_value());
    CHECK_FALSE(parse_u32("12z").has_value());
    CHECK_FALSE(parse_u32("").has_value());
    std::vector<uint8_t> b;
    REQUIRE(parse_hex_bytes("64A1280000", b));
    CHECK(b == std::vector<uint8_t>{0x64, 0xA1, 0x28, 0x00, 0x00});
    CHECK_FALSE(parse_hex_bytes("6", b));
    CHECK_FALSE(parse_hex_bytes("G0", b));
    CHECK(hex8(0x18E930) == "0x0018E930");
}
```

`tests/host/test_symbol_db.cpp`:
```cpp
#include <doctest/doctest.h>
#include <filesystem>
#include <fstream>

#include <xkrnl/exports.h>
#include "symbols/symbol_db.h"

using namespace host::symbols;
namespace fs = std::filesystem;

static void write(const fs::path& p, const char* text) {
    std::ofstream(p, std::ios::binary) << text;
}

TEST_CASE("SymbolDb loads every symbols file and answers address queries") {
    const fs::path dir = fs::temp_directory_path() / "jsrf_symdb_test";
    fs::create_directories(dir);
    write(dir / "functions.csv",
          "address,size,name,section,origin\n"
          "0x00011000,16,FUN_00011000,.text,game\n"
          "0x00148023,90,xapi__FUN_00148023,.text,xdk\n");
    write(dir / "xdk.csv",
          "address,name,library,callconv,redirect,prologue\n"
          "0x00148023,xapi__FUN_00148023,XAPILIB,unknown,no,A13C0C1E00\n"
          "0x00198F10,D3DDevice_Swap,D3D8,stdcall,yes,558BEC83EC\n");
    write(dir / "fs_accesses.csv",
          "address,length,bytes,disasm,fs_offset,function_address,function,class\n"
          "0x0017E40E,6,64A128000000,\"MOV EAX,FS:[0x28]\",0x00000028,0x0017E3F8,FUN_0017E3F8,kpcr\n"
          "0x0017F000,8,648B0C8500000000,\"MOV ECX,FS:[EAX*4]\",,,,dynamic\n");
    write(dir / "kernel_imports.csv",
          "slot,thunk_address,ordinal,name\n"
          "0,0x001C3F60,187,NtClose\n");

    SymbolDb db;
    std::string err;
    REQUIRE_MESSAGE(db.load(dir, err), err);
    REQUIRE(db.functions().size() == 2);
    REQUIRE(db.xdk().size() == 2);
    CHECK(db.xdk()[1].redirect);
    CHECK(db.xdk()[1].prologue == std::vector<uint8_t>{0x55, 0x8B, 0xEC, 0x83, 0xEC});
    REQUIRE(db.fs_accesses().size() == 2);
    CHECK(db.fs_accesses()[0].fs_offset == 0x28);
    CHECK(db.fs_accesses()[0].function_address == 0x0017E3F8);
    CHECK(db.fs_accesses()[0].cls == "kpcr");
    CHECK(db.fs_accesses()[1].fs_offset == -1);
    CHECK(db.fs_accesses()[1].function_address == 0);
    REQUIRE(db.kernel_imports().size() == 1);
    CHECK(db.kernel_imports()[0].ordinal == 187);

    CHECK(db.function_containing(0x00148023)->name == "xapi__FUN_00148023");
    CHECK(db.function_containing(0x00148064)->name == "xapi__FUN_00148023");
    CHECK(db.function_containing(0x0014807D) == nullptr);   // one past the end (0x148023 + 90)
    CHECK(db.function_containing(0x00010000) == nullptr);
    CHECK(db.describe(0x00148064) == "xapi__FUN_00148023+0x41");
    CHECK(db.describe(0x00011000) == "FUN_00011000");
    CHECK(db.describe(0x00200000) == "0x00200000");
}

TEST_CASE("SymbolDb::load reports a missing file") {
    SymbolDb db;
    std::string err;
    CHECK_FALSE(db.load(fs::temp_directory_path() / "jsrf_no_such_dir", err));
    CHECK(err.find("functions.csv") != std::string::npos);
}

TEST_CASE("committed symbols/kernel_imports.csv agrees with the xkrnl export table") {
    SymbolDb db;
    std::string err;
    REQUIRE_MESSAGE(db.load(fs::path(JSRF_SOURCE_DIR) / "symbols", err), err);
    REQUIRE(db.kernel_imports().size() == xkrnl::kernel_exports().size);
    for (const KernelImport& k : db.kernel_imports()) {
        const xkrnl::KernelExport* e = xkrnl::find_kernel_export(k.ordinal);
        REQUIRE_MESSAGE(e, "ordinal ", k.ordinal, " missing from xkrnl table");
        if (!k.name.empty()) CHECK(k.name == e->name);
    }
}
```

Append inside the `if(JSRF_BUILD_HOST)` block of `tests/CMakeLists.txt`:
```cmake
  target_sources(jsrf_tests PRIVATE host/test_csv.cpp host/test_symbol_db.cpp)
```
Append to `host/CMakeLists.txt` (after `add_library`):
```cmake
target_sources(jsrf_host_core PRIVATE symbols/csv.cpp symbols/symbol_db.cpp)
```

- [ ] **Step 2: Run to verify it fails**

Run `scripts/build.ps1 -Preset win-x86-debug`. Expected: the build fails because the `symbols/*.h` and `.cpp` files don't exist.

- [ ] **Step 3: Implement**

`host/symbols/csv.h`:
```cpp
#pragma once
#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace host::symbols {

struct CsvTable {
    std::vector<std::string> header;
    std::vector<std::vector<std::string>> rows;
    // Index of the named column, or -1.
    int col(std::string_view name) const;
};

// RFC 4180 subset: comma separated; fields may be double-quoted with "" escapes; LF or CRLF line ends.
// The first record is the header; every row must have exactly as many fields.
bool parse_csv(std::string_view text, CsvTable& out, std::string& err);
bool load_csv(const std::filesystem::path& path, CsvTable& out, std::string& err);

// "0x..." as hex or plain decimal; the whole string must be consumed.
std::optional<uint32_t> parse_u32(std::string_view s);
// Pairs of hex digits, no separators.
bool parse_hex_bytes(std::string_view s, std::vector<uint8_t>& out);
// Formats as 0x%08X.
std::string hex8(uint32_t v);

}  // namespace host::symbols
```

`host/symbols/csv.cpp`:
```cpp
#include "symbols/csv.h"

#include <charconv>
#include <cstdio>

#include "util/file.h"

namespace host::symbols {

int CsvTable::col(std::string_view name) const {
    for (size_t i = 0; i < header.size(); ++i) {
        if (header[i] == name) return int(i);
    }
    return -1;
}

bool parse_csv(std::string_view t, CsvTable& out, std::string& err) {
    out = CsvTable{};
    std::vector<std::vector<std::string>> records;
    std::vector<std::string> rec;
    std::string field;
    bool in_quotes = false;
    size_t line = 1;
    auto end_field = [&] {
        rec.push_back(std::move(field));
        field.clear();
    };
    auto end_record = [&] {
        end_field();
        records.push_back(std::move(rec));
        rec.clear();
    };
    for (size_t i = 0; i < t.size(); ++i) {
        const char c = t[i];
        if (in_quotes) {
            if (c == '"') {
                if (i + 1 < t.size() && t[i + 1] == '"') {
                    field.push_back('"');
                    ++i;
                } else {
                    in_quotes = false;
                }
            } else {
                if (c == '\n') ++line;
                field.push_back(c);
            }
        } else if (c == '"') {
            if (!field.empty()) {
                err = "line " + std::to_string(line) + ": quote inside an unquoted field";
                return false;
            }
            in_quotes = true;
        } else if (c == ',') {
            end_field();
        } else if (c == '\r') {
            // CR of CRLF: ignored.
        } else if (c == '\n') {
            end_record();
            ++line;
        } else {
            field.push_back(c);
        }
    }
    if (in_quotes) {
        err = "unterminated quoted field";
        return false;
    }
    if (!field.empty() || !rec.empty()) end_record();
    if (records.empty()) {
        err = "empty CSV";
        return false;
    }
    out.header = std::move(records[0]);
    for (size_t r = 1; r < records.size(); ++r) {
        if (records[r].size() != out.header.size()) {
            err = "row " + std::to_string(r) + " has " + std::to_string(records[r].size()) + " fields, expected " +
                  std::to_string(out.header.size());
            return false;
        }
        out.rows.push_back(std::move(records[r]));
    }
    return true;
}

bool load_csv(const std::filesystem::path& path, CsvTable& out, std::string& err) {
    std::string text;
    if (!read_text_file(path, text, err)) return false;
    if (!parse_csv(text, out, err)) {
        err = path.filename().string() + ": " + err;
        return false;
    }
    return true;
}

std::optional<uint32_t> parse_u32(std::string_view s) {
    int base = 10;
    if (s.size() > 2 && s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
        s.remove_prefix(2);
        base = 16;
    }
    if (s.empty()) return std::nullopt;
    uint32_t v = 0;
    const auto [p, ec] = std::from_chars(s.data(), s.data() + s.size(), v, base);
    if (ec != std::errc{} || p != s.data() + s.size()) return std::nullopt;
    return v;
}

bool parse_hex_bytes(std::string_view s, std::vector<uint8_t>& out) {
    out.clear();
    if (s.size() % 2 != 0) return false;
    for (size_t i = 0; i < s.size(); i += 2) {
        uint8_t b = 0;
        const auto [p, ec] = std::from_chars(s.data() + i, s.data() + i + 2, b, 16);
        if (ec != std::errc{} || p != s.data() + i + 2) return false;
        out.push_back(b);
    }
    return true;
}

std::string hex8(uint32_t v) {
    char buf[16];
    std::snprintf(buf, sizeof buf, "0x%08X", v);
    return buf;
}

}  // namespace host::symbols
```

`host/symbols/symbol_db.h`:
```cpp
#pragma once
// Typed view of the committed symbols/*.csv exports (spec §12.1).
#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

namespace host::symbols {

struct FunctionSym {
    uint32_t address = 0, size = 0;
    std::string name, section, origin;
};

struct XdkSym {
    uint32_t address = 0;
    std::string name, library, callconv;
    bool redirect = false;
    std::vector<uint8_t> prologue;
};

struct FsAccess {
    uint32_t address = 0, length = 0;
    std::vector<uint8_t> bytes;
    int64_t fs_offset = -1;         // -1 for class "dynamic"
    uint32_t function_address = 0;  // 0 when not inside a function
    std::string function, cls;      // cls: "tib" | "kpcr" | "dynamic"
};

struct KernelImport {
    uint32_t slot = 0, thunk_address = 0, ordinal = 0;
    std::string name;
};

class SymbolDb {
public:
    // Loads functions.csv, xdk.csv, fs_accesses.csv and kernel_imports.csv from dir.
    bool load(const std::filesystem::path& dir, std::string& err);
    // Inserts a function, keeping functions() sorted by address.
    void add_function(FunctionSym f);
    // The function whose [address, address + size) contains addr, or nullptr.
    const FunctionSym* function_containing(uint32_t addr) const;
    // "name" at a function start, "name+0x41" inside one, otherwise "0x%08X".
    std::string describe(uint32_t addr) const;

    const std::vector<FunctionSym>& functions() const { return functions_; }
    const std::vector<XdkSym>& xdk() const { return xdk_; }
    const std::vector<FsAccess>& fs_accesses() const { return fs_; }
    const std::vector<KernelImport>& kernel_imports() const { return kernel_; }

private:
    std::vector<FunctionSym> functions_;
    std::vector<XdkSym> xdk_;
    std::vector<FsAccess> fs_;
    std::vector<KernelImport> kernel_;
};

}  // namespace host::symbols
```

`host/symbols/symbol_db.cpp`:
```cpp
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
        if (!r[c[3]].empty()) {
            uint32_t off = 0;
            if (!u32_field(r[c[3]], off, "fs_accesses.csv", err)) return false;
            a.fs_offset = off;
        }
        if (!r[c[4]].empty() && !u32_field(r[c[4]], a.function_address, "fs_accesses.csv", err)) return false;
        a.function = r[c[5]];
        a.cls = r[c[6]];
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
    return true;
}

void SymbolDb::add_function(FunctionSym f) {
    auto it = std::upper_bound(functions_.begin(), functions_.end(), f.address,
                               [](uint32_t a, const FunctionSym& s) { return a < s.address; });
    functions_.insert(it, std::move(f));
}

const FunctionSym* SymbolDb::function_containing(uint32_t addr) const {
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
```

- [ ] **Step 4: Run tests to verify they pass**

Run `scripts/build.ps1 -Preset win-x86-debug`. Expected: all tests pass, including the committed-symbols cross-check.

- [ ] **Step 5: Commit**

```bash
cd "/c/Users/jaylo/JSRF Decompilation" && git add host tests && git commit -m "Add CSV parser and SymbolDb for committed symbol exports

Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>"
```

## Task 9: x86 patch helpers and `ExecArena`

**Files:**
- Create: `host/patch/x86.h`, `host/patch/x86.cpp`, `host/patch/exec_arena.h`, `host/patch/exec_arena.cpp`, `tests/host/test_x86_patch.cpp`
- Modify: `host/CMakeLists.txt`, `tests/CMakeLists.txt`

**Interfaces:**
- Produces (namespace `host::patch`):
```cpp
constexpr uint8_t kOpCallRel32 = 0xE8, kOpJmpRel32 = 0xE9, kOpNop = 0x90;
std::array<uint8_t, 5> encode_rel32(uint8_t opcode, uintptr_t from, uintptr_t to);  // rel = to - (from + 5)
void write_with_nops(uint8_t* site, std::span<const uint8_t> code, size_t total_len); // code, then NOPs to total_len
class ExecArena {                 // RWX memory, freed only when the arena is destroyed
 public:
  uint8_t* alloc(size_t size);    // 16-byte aligned; throws std::bad_alloc
};
void flush_icache(const void* p, size_t n);
```

- [ ] **Step 1: Write the failing tests**

`tests/host/test_x86_patch.cpp`:
```cpp
#include <doctest/doctest.h>
#include <cstring>

#include "patch/exec_arena.h"
#include "patch/x86.h"

using namespace host::patch;

TEST_CASE("encode_rel32 computes target - (site + 5)") {
    const auto jmp = encode_rel32(kOpJmpRel32, 0x00011000, 0x00011010);
    CHECK(jmp == std::array<uint8_t, 5>{0xE9, 0x0B, 0x00, 0x00, 0x00});
    const auto back = encode_rel32(kOpCallRel32, 0x00011010, 0x00011000);
    CHECK(back == std::array<uint8_t, 5>{0xE8, 0xEB, 0xFF, 0xFF, 0xFF});
}

TEST_CASE("write_with_nops pads to the instruction length") {
    uint8_t buf[8] = {1, 2, 3, 4, 5, 6, 7, 8};
    const uint8_t code[5] = {0xE8, 0, 0, 0, 0};
    write_with_nops(buf, code, 7);
    const uint8_t want[8] = {0xE8, 0, 0, 0, 0, 0x90, 0x90, 8};
    CHECK(std::memcmp(buf, want, 8) == 0);
}

TEST_CASE("ExecArena memory is executable and aligned") {
    ExecArena arena;
    uint8_t* p = arena.alloc(6);
    CHECK(reinterpret_cast<uintptr_t>(p) % 16 == 0);
    const uint8_t mov_eax_42_ret[6] = {0xB8, 42, 0, 0, 0, 0xC3};
    std::memcpy(p, mov_eax_42_ret, 6);
    flush_icache(p, 6);
    CHECK(reinterpret_cast<int(__cdecl*)()>(p)() == 42);
    uint8_t* q = arena.alloc(100000);   // larger than one chunk
    CHECK(q != nullptr);
    CHECK(q != p);
}
```

Append inside `if(JSRF_BUILD_HOST)` in `tests/CMakeLists.txt`:
```cmake
  target_sources(jsrf_tests PRIVATE host/test_x86_patch.cpp)
```
Append to `host/CMakeLists.txt`:
```cmake
target_sources(jsrf_host_core PRIVATE patch/x86.cpp patch/exec_arena.cpp)
```

- [ ] **Step 2: Run to verify it fails**

Run `scripts/build.ps1 -Preset win-x86-debug`. Expected: the build fails because the `patch/*` files don't exist.

- [ ] **Step 3: Implement**

`host/patch/x86.h`:
```cpp
#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <span>

namespace host::patch {

constexpr uint8_t kOpCallRel32 = 0xE8;
constexpr uint8_t kOpJmpRel32 = 0xE9;
constexpr uint8_t kOpNop = 0x90;

// `opcode rel32` placed at `from`, transferring to `to`.
std::array<uint8_t, 5> encode_rel32(uint8_t opcode, uintptr_t from, uintptr_t to);

// Copies `code` to `site` and fills the rest of [site, site + total_len) with NOPs.
void write_with_nops(uint8_t* site, std::span<const uint8_t> code, size_t total_len);

}  // namespace host::patch
```

`host/patch/x86.cpp`:
```cpp
#include "patch/x86.h"

#include <cstring>

namespace host::patch {

std::array<uint8_t, 5> encode_rel32(uint8_t opcode, uintptr_t from, uintptr_t to) {
    const uint32_t rel = uint32_t(to) - uint32_t(from + 5);
    std::array<uint8_t, 5> out{opcode};
    std::memcpy(out.data() + 1, &rel, 4);
    return out;
}

void write_with_nops(uint8_t* site, std::span<const uint8_t> code, size_t total_len) {
    std::memcpy(site, code.data(), code.size());
    std::memset(site + code.size(), kOpNop, total_len - code.size());
}

}  // namespace host::patch
```

`host/patch/exec_arena.h`:
```cpp
#pragma once
#include <cstddef>
#include <cstdint>
#include <vector>

namespace host::patch {

// Bump allocator over RWX pages for generated stubs. Memory lives until the arena is destroyed.
class ExecArena {
public:
    ExecArena() = default;
    ~ExecArena();
    ExecArena(const ExecArena&) = delete;
    ExecArena& operator=(const ExecArena&) = delete;

    // `size` bytes, 16-byte aligned. Throws std::bad_alloc if the OS refuses.
    uint8_t* alloc(size_t size);

private:
    static constexpr size_t kChunk = 64 * 1024;
    std::vector<uint8_t*> chunks_;
    uint8_t* cur_ = nullptr;
    size_t left_ = 0;
};

void flush_icache(const void* p, size_t n);

}  // namespace host::patch
```

`host/patch/exec_arena.cpp`:
```cpp
#include "patch/exec_arena.h"

#include <windows.h>

#include <algorithm>
#include <new>

namespace host::patch {

ExecArena::~ExecArena() {
    for (uint8_t* c : chunks_) VirtualFree(c, 0, MEM_RELEASE);
}

uint8_t* ExecArena::alloc(size_t size) {
    size = (size + 15) & ~size_t(15);
    if (size > left_) {
        const size_t chunk = std::max(kChunk, size);
        auto* p = static_cast<uint8_t*>(VirtualAlloc(nullptr, chunk, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE));
        if (!p) throw std::bad_alloc();
        chunks_.push_back(p);
        cur_ = p;
        left_ = chunk;
    }
    uint8_t* out = cur_;
    cur_ += size;
    left_ -= size;
    return out;
}

void flush_icache(const void* p, size_t n) {
    FlushInstructionCache(GetCurrentProcess(), p, n);
}

}  // namespace host::patch
```

- [ ] **Step 4: Run tests to verify they pass**

Run `scripts/build.ps1 -Preset win-x86-debug`. Expected: all tests pass.

- [ ] **Step 5: Commit**

```bash
cd "/c/Users/jaylo/JSRF Decompilation" && git add host tests && git commit -m "Add rel32 patch helpers and RWX stub arena

Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>"
```

## Task 10: Trap stubs (`host/patch/trap`)

**Files:**
- Create: `host/patch/trap.h`, `host/patch/trap.cpp`, `tests/host/test_trap.cpp`
- Modify: `host/CMakeLists.txt`, `tests/CMakeLists.txt`

**Interfaces:**
- Consumes: `ExecArena`, `flush_icache`, `encode_rel32` (Task 9), `symbols::SymbolDb::describe` and `symbols::hex8` (Task 8).
- Produces (namespace `host::patch`):
```cpp
enum class TrapKind : uint8_t { Kernel, Xdk };
struct TrapInfo { TrapKind kind; std::string name; uint32_t value; };   // value: ordinal or original address
using TrapHandler = void (*)(uint32_t trap_id, uint32_t return_address);
void set_trap_handler(TrapHandler handler);
class TrapTable {
 public:
  explicit TrapTable(ExecArena& arena);
  uint32_t make_stub(TrapInfo info);         // address of `push id; jmp jsrf_trap_common`
  const TrapInfo& info(uint32_t id) const;
  size_t size() const;
};
// "TRAP kernel NtClose (ordinal 187) called from 0x00148064 [xapi__FUN_00148023+0x41]"
// "TRAP xdk CreateThread (0x00147F53) called from ..."; the [..] part only when syms != nullptr.
std::string format_trap(const TrapInfo& info, uint32_t return_address, const symbols::SymbolDb* syms);
```
- **Stub ABI.** A stub is entered by a CALL or JMP from Xbox code, with `[esp]` = the trapped call's return address. It pushes the trap id. `jsrf_trap_common` then calls `handler(id, return_address)`. If the handler returns (only test handlers do), it drops the id and executes `ret`, back to the caller. That only balances the stack for argument-less cdecl callers. Production handlers never return.

- [ ] **Step 1: Write the failing tests**

`tests/host/test_trap.cpp`:
```cpp
#include <doctest/doctest.h>

#include "patch/exec_arena.h"
#include "patch/trap.h"
#include "symbols/symbol_db.h"

using namespace host::patch;

namespace {
uint32_t g_id = 0xFFFFFFFF;
uint32_t g_ret = 0;
int g_calls = 0;
void record(uint32_t id, uint32_t ret) {
    g_id = id;
    g_ret = ret;
    ++g_calls;
}
}  // namespace

TEST_CASE("trap stubs pass their id and the caller's return address to the handler") {
    ExecArena arena;
    TrapTable traps(arena);
    const uint32_t a = traps.make_stub({TrapKind::Kernel, "NtClose", 187});
    const uint32_t b = traps.make_stub({TrapKind::Xdk, "D3DDevice_Swap", 0x00198F10});
    REQUIRE(traps.size() == 2);
    CHECK(traps.info(1).name == "D3DDevice_Swap");
    set_trap_handler(&record);

    g_calls = 0;
    reinterpret_cast<void(__cdecl*)()>(uintptr_t(b))();
    CHECK(g_calls == 1);
    CHECK(g_id == 1);
    CHECK(g_ret != 0);

    reinterpret_cast<void(__cdecl*)()>(uintptr_t(a))();
    CHECK(g_calls == 2);
    CHECK(g_id == 0);
    set_trap_handler(nullptr);
}

TEST_CASE("format_trap describes kernel and xdk traps") {
    host::symbols::SymbolDb syms;
    syms.add_function({0x00148023, 90, "xapi__FUN_00148023", ".text", "xdk"});
    CHECK(format_trap({TrapKind::Kernel, "NtClose", 187}, 0x00148064, &syms) ==
          "TRAP kernel NtClose (ordinal 187) called from 0x00148064 [xapi__FUN_00148023+0x41]");
    CHECK(format_trap({TrapKind::Xdk, "CreateThread", 0x00147F53}, 0x00148064, nullptr) ==
          "TRAP xdk CreateThread (0x00147F53) called from 0x00148064");
}
```

Append inside `if(JSRF_BUILD_HOST)` in `tests/CMakeLists.txt`:
```cmake
  target_sources(jsrf_tests PRIVATE host/test_trap.cpp)
```
Append to `host/CMakeLists.txt`:
```cmake
target_sources(jsrf_host_core PRIVATE patch/trap.cpp)
```

- [ ] **Step 2: Run to verify it fails**

Run `scripts/build.ps1 -Preset win-x86-debug`. Expected: the build fails because `patch/trap.h` is missing.

- [ ] **Step 3: Implement**

`host/patch/trap.h`:
```cpp
#pragma once
// Trap stubs: every unimplemented kernel import / XDK function lands here (spec §6.3).
#include <cstdint>
#include <string>
#include <vector>

#include "patch/exec_arena.h"

namespace host::symbols {
class SymbolDb;
}

namespace host::patch {

enum class TrapKind : uint8_t { Kernel, Xdk };

struct TrapInfo {
    TrapKind kind;
    std::string name;
    uint32_t value;  // kernel ordinal, or the XDK function's original address
};

using TrapHandler = void (*)(uint32_t trap_id, uint32_t return_address);

// Global handler called by every stub. With no handler set, a trap executes __debugbreak().
void set_trap_handler(TrapHandler handler);

class TrapTable {
public:
    explicit TrapTable(ExecArena& arena) : arena_(arena) {}
    // Generates `push imm32 id; jmp jsrf_trap_common` and returns its address.
    uint32_t make_stub(TrapInfo info);
    const TrapInfo& info(uint32_t id) const { return infos_.at(id); }
    size_t size() const { return infos_.size(); }

private:
    ExecArena& arena_;
    std::vector<TrapInfo> infos_;
};

std::string format_trap(const TrapInfo& info, uint32_t return_address, const symbols::SymbolDb* syms);

}  // namespace host::patch
```

`host/patch/trap.cpp`:
```cpp
#include "patch/trap.h"

#include <cstring>

#include "patch/x86.h"
#include "symbols/csv.h"
#include "symbols/symbol_db.h"

namespace {
host::patch::TrapHandler g_handler = nullptr;
}

extern "C" void __cdecl jsrf_trap_dispatch(uint32_t id, uint32_t return_address) {
    if (g_handler) {
        g_handler(id, return_address);
    } else {
        __debugbreak();
    }
}

// Entered with [esp] = trap id (pushed by the stub), [esp+4] = return address of the trapped call.
extern "C" __declspec(naked) void jsrf_trap_common() {
    __asm {
        mov eax, [esp]
        mov ecx, [esp+4]
        push ecx
        push eax
        call jsrf_trap_dispatch
        add esp, 8
        add esp, 4
        ret
    }
}

namespace host::patch {

void set_trap_handler(TrapHandler handler) {
    g_handler = handler;
}

uint32_t TrapTable::make_stub(TrapInfo info) {
    const uint32_t id = uint32_t(infos_.size());
    infos_.push_back(std::move(info));
    uint8_t* p = arena_.alloc(10);
    p[0] = 0x68;  // push imm32
    std::memcpy(p + 1, &id, 4);
    const auto jmp = encode_rel32(kOpJmpRel32, uintptr_t(p + 5), uintptr_t(&jsrf_trap_common));
    std::memcpy(p + 5, jmp.data(), jmp.size());
    flush_icache(p, 10);
    return uint32_t(uintptr_t(p));
}

std::string format_trap(const TrapInfo& info, uint32_t return_address, const symbols::SymbolDb* syms) {
    std::string s = "TRAP ";
    if (info.kind == TrapKind::Kernel) {
        s += "kernel " + info.name + " (ordinal " + std::to_string(info.value) + ")";
    } else {
        s += "xdk " + info.name + " (" + symbols::hex8(info.value) + ")";
    }
    s += " called from " + symbols::hex8(return_address);
    if (syms) s += " [" + syms->describe(return_address) + "]";
    return s;
}

}  // namespace host::patch
```

- [ ] **Step 4: Run tests to verify they pass**

Run `scripts/build.ps1 -Preset win-x86-debug`. Expected: all tests pass.

- [ ] **Step 5: Commit**

```bash
cd "/c/Users/jaylo/JSRF Decompilation" && git add host tests && git commit -m "Add trap stubs and trap formatting

Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>"
```

## Task 11: `fs:` rewriter and fake-KPCR TLS slot

**Files:**
- Create: `host/patch/fs_rewrite.h`, `host/patch/fs_rewrite.cpp`, `host/runtime/fs_tls.h`, `host/runtime/fs_tls.cpp`, `tests/host/test_fs_rewrite.cpp`
- Modify: `host/CMakeLists.txt`, `tests/CMakeLists.txt`

**Interfaces:**
- Consumes: `ExecArena`, `flush_icache`, `encode_rel32`, `write_with_nops`, `kOpCallRel32` (Task 9), `symbols::hex8` (Task 8).
- Produces (namespace `host::runtime`):
```cpp
uint32_t fake_kpcr_tls_slot();          // TlsAlloc'd once; aborts if >= 64
void set_current_fake_kpcr(void* kpcr); // TlsSetValue(slot, kpcr)
```
- Produces (namespace `host::patch`):
```cpp
constexpr uint32_t kTebTlsSlotsOffset = 0xE10;   // TEB.TlsSlots on x86
enum class FsOp : uint8_t { Load32, LoadZx8, LoadZx16, Store32 };
struct FsInstr { FsOp op; uint8_t reg; uint32_t disp; uint8_t length; };
std::optional<FsInstr> decode_fs(std::span<const uint8_t> bytes);
std::vector<uint8_t> build_fs_stub(const FsInstr& in, uint32_t tls_slot);
bool rewrite_fs_site(uint8_t* site, size_t length, ExecArena& arena, uint32_t tls_slot, std::string& err);
```

**Supported forms (spec §6.2 step 5).** Register numbers: EAX=0, ECX=1, EDX=2, EBX=3, ESP=4, EBP=5, ESI=6, EDI=7. ESP is rejected.

| Bytes | Instruction | Length |
|---|---|---|
| `64 A1 d32` | `mov eax, fs:[d32]` | 6 |
| `64 A3 d32` | `mov fs:[d32], eax` | 6 |
| `64 8B /r` (modrm `00 reg 101`) `d32` | `mov r32, fs:[d32]` | 7 |
| `64 89 /r` (modrm `00 reg 101`) `d32` | `mov fs:[d32], r32` | 7 |
| `64 0F B6 /r d32` | `movzx r32, byte fs:[d32]` | 8 |
| `64 0F B7 /r d32` | `movzx r32, word fs:[d32]` | 8 |

**Stub shapes:**
- Loads use the destination register as scratch: `mov r, fs:[0xE10+4*slot]; mov/movzx r, [r+d32]; ret`.
- Stores: `push s; mov s, fs:[0xE10+4*slot]; mov [s+d32], r; pop s; ret`, with `s = (r == EAX) ? ECX : EAX`.
- None of these instructions modify EFLAGS.

- [ ] **Step 1: Write the failing tests**

`tests/host/test_fs_rewrite.cpp`:
```cpp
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
    auto a = decode_fs(std::vector<uint8_t>{0x64, 0xA1, 0x28, 0, 0, 0});
    REQUIRE(a);
    CHECK(a->op == FsOp::Load32);
    CHECK(a->reg == 0);
    CHECK(a->disp == 0x28);
    CHECK(a->length == 6);

    auto b = decode_fs(std::vector<uint8_t>{0x64, 0x8B, 0x0D, 0x04, 0, 0, 0});   // mov ecx, fs:[4]
    REQUIRE(b);
    CHECK(b->reg == 1);
    CHECK(b->length == 7);

    auto c = decode_fs(std::vector<uint8_t>{0x64, 0x0F, 0xB6, 0x05, 0x24, 0, 0, 0});   // movzx eax, byte fs:[0x24]
    REQUIRE(c);
    CHECK(c->op == FsOp::LoadZx8);
    CHECK(c->length == 8);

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
    kpcr[0x24] = 0x7F;
    host::runtime::set_current_fake_kpcr(kpcr);

    // mov eax, fs:[0x28]; ret
    CHECK(call(make_rewritten(arena, {0x64, 0xA1, 0x28, 0, 0, 0, 0xC3}, 0, 6)) == 0xCAFEBABE);
    // mov ecx, fs:[0x4]; mov eax, ecx; ret
    CHECK(call(make_rewritten(arena, {0x64, 0x8B, 0x0D, 0x04, 0, 0, 0, 0x89, 0xC8, 0xC3}, 0, 7)) == 0x11223344);
    // mov eax, -1; movzx eax, byte fs:[0x24]; ret
    CHECK(call(make_rewritten(arena, {0xB8, 0xFF, 0xFF, 0xFF, 0xFF, 0x64, 0x0F, 0xB6, 0x05, 0x24, 0, 0, 0, 0xC3}, 5, 8)) ==
          0x7F);
    // mov ecx, 0x12345678; mov fs:[0x30], ecx; ret
    call(make_rewritten(arena, {0xB9, 0x78, 0x56, 0x34, 0x12, 0x64, 0x89, 0x0D, 0x30, 0, 0, 0, 0xC3}, 5, 7));
    uint32_t v30 = 0;
    std::memcpy(&v30, kpcr + 0x30, 4);
    CHECK(v30 == 0x12345678);
    // mov eax, 0xA5A5A5A5; mov fs:[0x34], eax; ret
    call(make_rewritten(arena, {0xB8, 0xA5, 0xA5, 0xA5, 0xA5, 0x64, 0xA3, 0x34, 0, 0, 0, 0xC3}, 5, 6));
    uint32_t v34 = 0;
    std::memcpy(&v34, kpcr + 0x34, 4);
    CHECK(v34 == 0xA5A5A5A5);
    // stc; mov eax, fs:[0x28]; setc al; movzx eax, al; ret  -> carry survives the stub
    CHECK(call(make_rewritten(arena, {0xF9, 0x64, 0xA1, 0x28, 0, 0, 0, 0x0F, 0x92, 0xC0, 0x0F, 0xB6, 0xC0, 0xC3}, 1, 6)) ==
          1);
}

TEST_CASE("rewrite_fs_site refuses unsupported bytes") {
    ExecArena arena;
    uint8_t* p = arena.alloc(8);
    const uint8_t push_fs0[7] = {0x64, 0xFF, 0x35, 0, 0, 0, 0};
    std::memcpy(p, push_fs0, 7);
    std::string err;
    CHECK_FALSE(rewrite_fs_site(p, 7, arena, host::runtime::fake_kpcr_tls_slot(), err));
    CHECK(err.find("unsupported") != std::string::npos);
    CHECK(std::memcmp(p, push_fs0, 7) == 0);   // untouched
}
```

Append inside `if(JSRF_BUILD_HOST)` in `tests/CMakeLists.txt`:
```cmake
  target_sources(jsrf_tests PRIVATE host/test_fs_rewrite.cpp)
```
Append to `host/CMakeLists.txt`:
```cmake
target_sources(jsrf_host_core PRIVATE patch/fs_rewrite.cpp runtime/fs_tls.cpp)
```

- [ ] **Step 2: Run to verify it fails**

Run `scripts/build.ps1 -Preset win-x86-debug`. Expected: the build fails because `patch/fs_rewrite.h` and `runtime/fs_tls.h` are missing.

- [ ] **Step 3: Implement**

`host/runtime/fs_tls.h`:
```cpp
#pragma once
#include <cstdint>

namespace host::runtime {

// Windows TLS slot holding the calling thread's fake KPCR. Allocated on first use. Rewritten fs: stubs
// read it straight from TEB.TlsSlots (fs:[0xE10 + 4*slot]), which only covers slots 0..63, so the
// process aborts if TlsAlloc returns a higher index.
uint32_t fake_kpcr_tls_slot();

// Makes `kpcr` the fake KPCR for the calling thread.
void set_current_fake_kpcr(void* kpcr);

}  // namespace host::runtime
```

`host/runtime/fs_tls.cpp`:
```cpp
#include "runtime/fs_tls.h"

#include <windows.h>

#include <cstdio>
#include <cstdlib>

namespace host::runtime {

uint32_t fake_kpcr_tls_slot() {
    static const uint32_t slot = [] {
        const DWORD s = TlsAlloc();
        if (s == TLS_OUT_OF_INDEXES || s >= 64) {
            std::fprintf(stderr, "jsrf: TlsAlloc returned %lu; fs: stubs need a slot below 64\n", s);
            std::abort();
        }
        return uint32_t(s);
    }();
    return slot;
}

void set_current_fake_kpcr(void* kpcr) {
    TlsSetValue(fake_kpcr_tls_slot(), kpcr);
}

}  // namespace host::runtime
```

`host/patch/fs_rewrite.h`:
```cpp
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
```

`host/patch/fs_rewrite.cpp`:
```cpp
#include "patch/fs_rewrite.h"

#include <cstring>

#include "patch/x86.h"
#include "symbols/csv.h"

namespace host::patch {
namespace {
constexpr uint8_t kEsp = 4;
}

std::optional<FsInstr> decode_fs(std::span<const uint8_t> b) {
    if (b.size() < 6 || b[0] != 0x64) return std::nullopt;
    auto d32 = [&](size_t i) {
        uint32_t v = 0;
        std::memcpy(&v, b.data() + i, 4);
        return v;
    };
    switch (b[1]) {
        case 0xA1:
            return FsInstr{FsOp::Load32, 0, d32(2), 6};
        case 0xA3:
            return FsInstr{FsOp::Store32, 0, d32(2), 6};
        case 0x8B:
        case 0x89: {
            if (b.size() < 7 || (b[2] & 0xC7) != 0x05) return std::nullopt;  // need mod=00 rm=101
            const uint8_t reg = (b[2] >> 3) & 7;
            if (reg == kEsp) return std::nullopt;
            return FsInstr{b[1] == 0x8B ? FsOp::Load32 : FsOp::Store32, reg, d32(3), 7};
        }
        case 0x0F: {
            if (b.size() < 8 || (b[2] != 0xB6 && b[2] != 0xB7) || (b[3] & 0xC7) != 0x05) return std::nullopt;
            const uint8_t reg = (b[3] >> 3) & 7;
            if (reg == kEsp) return std::nullopt;
            return FsInstr{b[2] == 0xB6 ? FsOp::LoadZx8 : FsOp::LoadZx16, reg, d32(4), 8};
        }
        default:
            return std::nullopt;
    }
}

std::vector<uint8_t> build_fs_stub(const FsInstr& in, uint32_t tls_slot) {
    const uint32_t teb_slot = kTebTlsSlotsOffset + 4 * tls_slot;
    std::vector<uint8_t> c;
    auto put32 = [&](uint32_t v) {
        for (int i = 0; i < 4; ++i) c.push_back(uint8_t(v >> (8 * i)));
    };
    auto load_kpcr = [&](uint8_t r) {  // mov r, fs:[teb_slot]
        c.push_back(0x64);
        c.push_back(0x8B);
        c.push_back(uint8_t(0x05 | (r << 3)));
        put32(teb_slot);
    };
    const uint8_t r = in.reg;
    switch (in.op) {
        case FsOp::Load32:  // mov r, [r + disp32]
            load_kpcr(r);
            c.push_back(0x8B);
            c.push_back(uint8_t(0x80 | (r << 3) | r));
            put32(in.disp);
            break;
        case FsOp::LoadZx8:
        case FsOp::LoadZx16:  // movzx r, byte/word [r + disp32]
            load_kpcr(r);
            c.push_back(0x0F);
            c.push_back(in.op == FsOp::LoadZx8 ? 0xB6 : 0xB7);
            c.push_back(uint8_t(0x80 | (r << 3) | r));
            put32(in.disp);
            break;
        case FsOp::Store32: {  // push s; mov s, kpcr; mov [s + disp32], r; pop s
            const uint8_t s = (r == 0) ? 1 : 0;
            c.push_back(uint8_t(0x50 + s));
            load_kpcr(s);
            c.push_back(0x89);
            c.push_back(uint8_t(0x80 | (r << 3) | s));
            put32(in.disp);
            c.push_back(uint8_t(0x58 + s));
            break;
        }
    }
    c.push_back(0xC3);  // ret
    return c;
}

bool rewrite_fs_site(uint8_t* site, size_t length, ExecArena& arena, uint32_t tls_slot, std::string& err) {
    if (tls_slot >= 64) {
        err = "fake KPCR TLS slot must be below 64";
        return false;
    }
    const auto in = decode_fs({site, length});
    if (!in || in->length != length) {
        err = "unsupported fs: instruction at " + symbols::hex8(uint32_t(uintptr_t(site)));
        return false;
    }
    const auto stub = build_fs_stub(*in, tls_slot);
    uint8_t* p = arena.alloc(stub.size());
    std::memcpy(p, stub.data(), stub.size());
    flush_icache(p, stub.size());
    const auto call = encode_rel32(kOpCallRel32, uintptr_t(site), uintptr_t(p));
    write_with_nops(site, call, length);
    flush_icache(site, length);
    return true;
}

}  // namespace host::patch
```

- [ ] **Step 4: Run tests to verify they pass**

Run `scripts/build.ps1 -Preset win-x86-debug`. Expected: all tests pass, including the executing stub tests and the flags test.

- [ ] **Step 5: Commit**

```bash
cd "/c/Users/jaylo/JSRF Decompilation" && git add host tests && git commit -m "Add fs: instruction rewriter backed by a fake-KPCR TLS slot

Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>"
```

## Task 12: Fake KPCR/KTHREAD per Xbox thread (`host/runtime/xthread`)

**Files:**
- Create: `host/runtime/xthread.h`, `host/runtime/xthread.cpp`, `tests/host/test_xthread.cpp`
- Modify: `host/CMakeLists.txt`, `tests/CMakeLists.txt`

**Interfaces:**
- Consumes: `xbe::Tls`, `xbe::tls_index`, `xbe::tls_block_size` (Task 7), `runtime::set_current_fake_kpcr` (Task 11), and `rewrite_fs_site` in the test (Task 11).
- Produces (namespace `host::runtime`):
```cpp
namespace kpcr_off { constexpr uint32_t StackBase = 0x04, StackLimit = 0x08, Self = 0x18, SelfPcr = 0x1C,
                     Prcb = 0x20, Irql = 0x24, CurrentThread = 0x28, PrcbData = 0x28; }
namespace kthread_off { constexpr uint32_t TlsData = 0x28, UniqueThread = 0x12C; }
struct XboxThread { alignas(16) uint8_t kpcr[0x1000]; alignas(16) uint8_t kthread[0x1000];
                    uint32_t slots[64]; std::vector<uint8_t> tls_block; };
bool init_xbox_thread(XboxThread& t, const xbe::Tls* tls, std::span<const uint8_t> tls_template, std::string& err);
```
- Field values follow spec §6.2 step 6. `init_xbox_thread` also calls `set_current_fake_kpcr(t.kpcr)` for the calling thread.

- [ ] **Step 1: Write the failing test**

`tests/host/test_xthread.cpp`:
```cpp
#include <doctest/doctest.h>
#include <windows.h>

#include <cstring>
#include <memory>
#include <vector>

#include "patch/exec_arena.h"
#include "patch/fs_rewrite.h"
#include "runtime/fs_tls.h"
#include "runtime/xthread.h"

using namespace host::runtime;

static uint32_t rd(const uint8_t* base, uint32_t off) {
    uint32_t v = 0;
    std::memcpy(&v, base + off, 4);
    return v;
}

static uint32_t addr(const void* p) {
    return uint32_t(uintptr_t(p));
}

TEST_CASE("init_xbox_thread fills the fake KPCR/KTHREAD the way JSRF's CRT reads them") {
    auto t = std::make_unique<XboxThread>();
    const host::xbe::Tls tls{0, 0, 0x00264850, 0, 0x0C, 0};
    const uint8_t no_template[1] = {0};
    std::string err;
    REQUIRE_MESSAGE(init_xbox_thread(*t, &tls, std::span<const uint8_t>(no_template, 0), err), err);

    REQUIRE(t->tls_block.size() == 0x14);
    CHECK(rd(t->kpcr, kpcr_off::StackBase) == addr(&t->slots[64]));
    CHECK(rd(t->kpcr, kpcr_off::StackLimit) == addr(&t->slots[0]));
    CHECK(rd(t->kpcr, kpcr_off::Self) == addr(t->kpcr));
    CHECK(rd(t->kpcr, kpcr_off::SelfPcr) == addr(t->kpcr));
    CHECK(rd(t->kpcr, kpcr_off::Prcb) == addr(t->kpcr + kpcr_off::PrcbData));
    CHECK(t->kpcr[kpcr_off::Irql] == 0);
    CHECK(rd(t->kpcr, kpcr_off::CurrentThread) == addr(t->kthread));
    CHECK(rd(t->kthread, kthread_off::TlsData) == addr(t->tls_block.data()));
    CHECK(rd(t->kthread, kthread_off::UniqueThread) == GetCurrentThreadId());
    CHECK(t->slots[64 - 5] == addr(t->tls_block.data()));   // [StackBase + tls_index*4], tls_index = -5

    // The CRT's sequence: mov eax, fs:[0x28]; mov eax, [eax+0x28]; ret  ->  TLS block.
    host::patch::ExecArena arena;
    uint8_t* code = arena.alloc(16);
    const uint8_t crt[] = {0x64, 0xA1, 0x28, 0, 0, 0, 0x8B, 0x40, 0x28, 0xC3};
    std::memcpy(code, crt, sizeof crt);
    REQUIRE(host::patch::rewrite_fs_site(code, 6, arena, fake_kpcr_tls_slot(), err));
    CHECK(reinterpret_cast<uint32_t(__cdecl*)()>(code)() == addr(t->tls_block.data()));
}

TEST_CASE("init_xbox_thread copies the TLS template and rejects out-of-range indexes") {
    auto t = std::make_unique<XboxThread>();
    const host::xbe::Tls tls{0x1000, 0x1004, 0, 0, 0x0C, 0};
    const uint8_t tmpl[4] = {0xDE, 0xAD, 0xBE, 0xEF};
    std::string err;
    REQUIRE(init_xbox_thread(*t, &tls, tmpl, err));
    CHECK(std::memcmp(t->tls_block.data(), tmpl, 4) == 0);
    CHECK(t->tls_block[4] == 0);

    const host::xbe::Tls huge{0, 0x1000, 0, 0, 0, 0};   // index -1025: outside the 64-slot array
    CHECK_FALSE(init_xbox_thread(*t, &huge, {}, err));
    CHECK(err.find("TLS index") != std::string::npos);
}
```

Append inside `if(JSRF_BUILD_HOST)` in `tests/CMakeLists.txt`:
```cmake
  target_sources(jsrf_tests PRIVATE host/test_xthread.cpp)
```
Append to `host/CMakeLists.txt`:
```cmake
target_sources(jsrf_host_core PRIVATE runtime/xthread.cpp)
```

- [ ] **Step 2: Run to verify it fails**

Run `scripts/build.ps1 -Preset win-x86-debug`. Expected: the build fails because `runtime/xthread.h` is missing.

- [ ] **Step 3: Implement**

`host/runtime/xthread.h`:
```cpp
#pragma once
// Per-thread stand-ins for the Xbox KPCR and KTHREAD that rewritten fs: accesses read (spec §6.2 step 6).
#include <cstdint>
#include <span>
#include <string>
#include <vector>

#include "xbe/xbe.h"

namespace host::runtime {

namespace kpcr_off {
constexpr uint32_t StackBase = 0x04;      // NT_TIB.StackBase: Xbox code indexes TLS pointers below it
constexpr uint32_t StackLimit = 0x08;
constexpr uint32_t Self = 0x18;           // NT_TIB.Self
constexpr uint32_t SelfPcr = 0x1C;
constexpr uint32_t Prcb = 0x20;
constexpr uint32_t Irql = 0x24;           // byte
constexpr uint32_t CurrentThread = 0x28;  // PrcbData.CurrentThread
constexpr uint32_t PrcbData = 0x28;
}  // namespace kpcr_off

namespace kthread_off {
constexpr uint32_t TlsData = 0x28;
constexpr uint32_t UniqueThread = 0x12C;  // read by XAPI's thread-id helper at 0x147FA7
}  // namespace kthread_off

struct XboxThread {
    alignas(16) uint8_t kpcr[0x1000] = {};
    alignas(16) uint8_t kthread[0x1000] = {};
    uint32_t slots[64] = {};  // StackBase points one past the end; Xbox reads slots[64 + tls_index]
    std::vector<uint8_t> tls_block;
};

// Fills `t` for the calling Windows thread and installs it as that thread's fake KPCR.
// `tls` may be null (no TLS directory). Fails if the TLS index does not fit the 64-entry slot array.
bool init_xbox_thread(XboxThread& t, const xbe::Tls* tls, std::span<const uint8_t> tls_template, std::string& err);

}  // namespace host::runtime
```

`host/runtime/xthread.cpp`:
```cpp
#include "runtime/xthread.h"

#include <windows.h>

#include <algorithm>
#include <cstring>

#include "runtime/fs_tls.h"

namespace host::runtime {
namespace {

void put32(uint8_t* base, uint32_t off, uint32_t v) {
    std::memcpy(base + off, &v, 4);
}

uint32_t addr(const void* p) {
    return uint32_t(uintptr_t(p));
}

}  // namespace

bool init_xbox_thread(XboxThread& t, const xbe::Tls* tls, std::span<const uint8_t> tls_template, std::string& err) {
    std::memset(t.kpcr, 0, sizeof t.kpcr);
    std::memset(t.kthread, 0, sizeof t.kthread);
    std::memset(t.slots, 0, sizeof t.slots);

    const uint32_t size = tls ? xbe::tls_block_size(*tls) : 16;
    t.tls_block.assign(size, 0);
    std::copy_n(tls_template.begin(), std::min<size_t>(tls_template.size(), size), t.tls_block.begin());
    if (tls) {
        const int32_t idx = xbe::tls_index(*tls);
        if (idx < -64 || idx >= 0) {
            err = "TLS index " + std::to_string(idx) + " does not fit the 64-entry fake TLS slot array";
            return false;
        }
        t.slots[64 + idx] = addr(t.tls_block.data());
    }

    put32(t.kpcr, kpcr_off::StackBase, addr(t.slots + 64));
    put32(t.kpcr, kpcr_off::StackLimit, addr(t.slots));
    put32(t.kpcr, kpcr_off::Self, addr(t.kpcr));
    put32(t.kpcr, kpcr_off::SelfPcr, addr(t.kpcr));
    put32(t.kpcr, kpcr_off::Prcb, addr(t.kpcr + kpcr_off::PrcbData));
    t.kpcr[kpcr_off::Irql] = 0;  // PASSIVE_LEVEL
    put32(t.kpcr, kpcr_off::CurrentThread, addr(t.kthread));
    put32(t.kthread, kthread_off::TlsData, addr(t.tls_block.data()));
    put32(t.kthread, kthread_off::UniqueThread, GetCurrentThreadId());

    set_current_fake_kpcr(t.kpcr);
    return true;
}

}  // namespace host::runtime
```

- [ ] **Step 4: Run tests to verify they pass**

Run `scripts/build.ps1 -Preset win-x86-debug`. Expected: all tests pass.

- [ ] **Step 5: Commit**

```bash
cd "/c/Users/jaylo/JSRF Decompilation" && git add host tests && git commit -m "Add per-thread fake KPCR/KTHREAD and TLS setup

Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>"
```

## Task 13: Logging, CLI, and crash handler

**Files:**
- Create: `host/log.h`, `host/log.cpp`, `host/cli.h`, `host/cli.cpp`, `host/runtime/crash.h`, `host/runtime/crash.cpp`, `tests/host/test_log_cli.cpp`, `tests/host/test_crash.cpp`
- Modify: `host/CMakeLists.txt`, `tests/CMakeLists.txt`

**Interfaces:**
- Consumes: `symbols::SymbolDb::describe` (Task 8).
- Produces (namespace `host::log`):
```cpp
enum class Level { Debug, Info, Warn, Error };
bool init(const std::filesystem::path& file, std::string& err);  // truncates; mirrors to stderr
void write(Level level, const char* fmt, ...);                    // printf-style, one line
void flush();
std::string format_line(uint64_t ms, uint32_t tid, Level level, std::string_view msg);  // "[ms][tid] LEVEL: msg"
```
- Produces (namespace `host`):
```cpp
struct Options { std::filesystem::path xbe, data, userdata, log_file, symbols; bool check_layout = false; };
std::optional<Options> parse_cli(int argc, char** argv, const std::filesystem::path& exe_dir, std::string& err);
std::filesystem::path exe_dir();
extern const char* const kUsage;
```
  - Defaults: `data` = `xbe.parent_path()`, `userdata` = `exe_dir/"userdata"`, `log_file` = `exe_dir/"jsrf.log"`, `symbols` = `exe_dir/"symbols"`.
  - `--xbe` is required unless `--check-layout` is given.
- Produces (namespace `host::runtime`):
```cpp
std::vector<uint32_t> walk_ebp_chain(uint32_t ebp, size_t max_frames);
void install_crash_handler(const symbols::SymbolDb* syms, std::filesystem::path dump_path);
```

- [ ] **Step 1: Write the failing tests**

`tests/host/test_log_cli.cpp`:
```cpp
#include <doctest/doctest.h>

#include "cli.h"
#include "log.h"

TEST_CASE("log lines carry time, thread and level") {
    CHECK(host::log::format_line(1234, 77, host::log::Level::Error, "TRAP x") == "[1234][77] ERROR: TRAP x");
    CHECK(host::log::format_line(0, 1, host::log::Level::Info, "hi") == "[0][1] INFO: hi");
}

TEST_CASE("parse_cli applies defaults and validates flags") {
    const std::filesystem::path exe = "C:/jsrf/bin";
    std::string err;
    {
        char a0[] = "jsrf", a1[] = "--xbe", a2[] = "D:/game/default.xbe";
        char* argv[] = {a0, a1, a2};
        auto o = host::parse_cli(3, argv, exe, err);
        REQUIRE_MESSAGE(o, err);
        CHECK(o->xbe == "D:/game/default.xbe");
        CHECK(o->data == "D:/game");
        CHECK(o->userdata == exe / "userdata");
        CHECK(o->log_file == exe / "jsrf.log");
        CHECK(o->symbols == exe / "symbols");
        CHECK_FALSE(o->check_layout);
    }
    {
        char a0[] = "jsrf", a1[] = "--check-layout";
        char* argv[] = {a0, a1};
        auto o = host::parse_cli(2, argv, exe, err);
        REQUIRE(o);
        CHECK(o->check_layout);
    }
    {
        char a0[] = "jsrf", a1[] = "--xbe", a2[] = "x.xbe", a3[] = "--log", a4[] = "out.log", a5[] = "--symbols",
             a6[] = "syms", a7[] = "--data", a8[] = "media", a9[] = "--userdata", a10[] = "ud";
        char* argv[] = {a0, a1, a2, a3, a4, a5, a6, a7, a8, a9, a10};
        auto o = host::parse_cli(11, argv, exe, err);
        REQUIRE(o);
        CHECK(o->log_file == "out.log");
        CHECK(o->symbols == "syms");
        CHECK(o->data == "media");
        CHECK(o->userdata == "ud");
    }
    {
        char a0[] = "jsrf";
        char* argv[] = {a0};
        CHECK_FALSE(host::parse_cli(1, argv, exe, err));
        CHECK(err.find("--xbe") != std::string::npos);
    }
    {
        char a0[] = "jsrf", a1[] = "--bogus";
        char* argv[] = {a0, a1};
        CHECK_FALSE(host::parse_cli(2, argv, exe, err));
    }
    {
        char a0[] = "jsrf", a1[] = "--xbe";
        char* argv[] = {a0, a1};
        CHECK_FALSE(host::parse_cli(2, argv, exe, err));   // missing value
    }
}
```

`tests/host/test_crash.cpp`:
```cpp
#include <doctest/doctest.h>

#include <memory>

#include "runtime/crash.h"

TEST_CASE("walk_ebp_chain follows saved frame pointers until null or non-increasing") {
    auto frames = std::make_unique<uint32_t[]>(8);
    const uint32_t base = uint32_t(uintptr_t(frames.get()));
    frames[0] = base + 8;   // saved EBP -> frame at [2]
    frames[1] = 0x1111;     // return address
    frames[2] = base + 16;  // -> frame at [4]
    frames[3] = 0x2222;
    frames[4] = 0;          // end of chain
    frames[5] = 0x3333;
    const auto rets = host::runtime::walk_ebp_chain(base, 32);
    CHECK(rets == std::vector<uint32_t>{0x1111, 0x2222, 0x3333});
    CHECK(host::runtime::walk_ebp_chain(base, 2).size() == 2);
    CHECK(host::runtime::walk_ebp_chain(0, 32).empty());
    CHECK(host::runtime::walk_ebp_chain(0x10, 32).empty());   // unreadable
}
```

Append inside `if(JSRF_BUILD_HOST)` in `tests/CMakeLists.txt`:
```cmake
  target_sources(jsrf_tests PRIVATE host/test_log_cli.cpp host/test_crash.cpp)
```
Append to `host/CMakeLists.txt`:
```cmake
target_sources(jsrf_host_core PRIVATE log.cpp cli.cpp runtime/crash.cpp)
target_link_libraries(jsrf_host_core PUBLIC Dbghelp)
```

- [ ] **Step 2: Run to verify it fails**

Run `scripts/build.ps1 -Preset win-x86-debug`. Expected: the build fails because `log.h`, `cli.h` and `runtime/crash.h` are missing.

- [ ] **Step 3: Implement**

`host/log.h`:
```cpp
#pragma once
#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>

namespace host::log {

enum class Level { Debug, Info, Warn, Error };

// Opens (truncates) the log file. Every line is also written to stderr.
bool init(const std::filesystem::path& file, std::string& err);
// printf-style; writes one line. Thread-safe.
void write(Level level, const char* fmt, ...);
void flush();
// "[<ms since start>][<thread id>] <LEVEL>: <msg>"
std::string format_line(uint64_t ms, uint32_t tid, Level level, std::string_view msg);

}  // namespace host::log
```

`host/log.cpp`:
```cpp
#include "log.h"

#include <windows.h>

#include <chrono>
#include <cstdarg>
#include <cstdio>
#include <mutex>

namespace host::log {
namespace {

std::mutex g_mutex;
FILE* g_file = nullptr;
const auto g_start = std::chrono::steady_clock::now();

const char* level_name(Level l) {
    switch (l) {
        case Level::Debug: return "DEBUG";
        case Level::Info: return "INFO";
        case Level::Warn: return "WARN";
        case Level::Error: return "ERROR";
    }
    return "?";
}

}  // namespace

std::string format_line(uint64_t ms, uint32_t tid, Level level, std::string_view msg) {
    char prefix[64];
    std::snprintf(prefix, sizeof prefix, "[%llu][%u] %s: ", static_cast<unsigned long long>(ms), tid,
                  level_name(level));
    return std::string(prefix).append(msg);
}

bool init(const std::filesystem::path& file, std::string& err) {
    std::lock_guard lock(g_mutex);
    if (g_file) std::fclose(g_file);
    g_file = _wfopen(file.c_str(), L"wb");
    if (!g_file) {
        err = "cannot open log file " + file.string();
        return false;
    }
    return true;
}

void write(Level level, const char* fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    va_list ap2;
    va_copy(ap2, ap);
    const int n = std::vsnprintf(nullptr, 0, fmt, ap);
    std::string msg(n > 0 ? size_t(n) : 0, '\0');
    if (n > 0) std::vsnprintf(msg.data(), msg.size() + 1, fmt, ap2);
    va_end(ap2);
    va_end(ap);
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - g_start);
    const std::string line = format_line(uint64_t(ms.count()), GetCurrentThreadId(), level, msg) + "\n";
    std::lock_guard lock(g_mutex);
    std::fputs(line.c_str(), stderr);
    if (g_file) std::fputs(line.c_str(), g_file);
}

void flush() {
    std::lock_guard lock(g_mutex);
    std::fflush(stderr);
    if (g_file) std::fflush(g_file);
}

}  // namespace host::log
```

`host/cli.h`:
```cpp
#pragma once
#include <filesystem>
#include <optional>
#include <string>

namespace host {

struct Options {
    std::filesystem::path xbe, data, userdata, log_file, symbols;
    bool check_layout = false;
};

extern const char* const kUsage;

// Parses jsrf.exe's command line (spec §12.2 item 8). On error returns nullopt and sets err.
std::optional<Options> parse_cli(int argc, char** argv, const std::filesystem::path& exe_dir, std::string& err);

// Directory containing the running executable.
std::filesystem::path exe_dir();

}  // namespace host
```

`host/cli.cpp`:
```cpp
#include "cli.h"

#include <windows.h>

#include <string_view>

namespace host {

const char* const kUsage =
    "usage: jsrf --xbe <default.xbe> [--data <dir>] [--userdata <dir>] [--log <file>] [--symbols <dir>]\n"
    "       jsrf --check-layout\n";

std::optional<Options> parse_cli(int argc, char** argv, const std::filesystem::path& exe_dir, std::string& err) {
    Options o;
    bool have_data = false;
    o.userdata = exe_dir / "userdata";
    o.log_file = exe_dir / "jsrf.log";
    o.symbols = exe_dir / "symbols";
    for (int i = 1; i < argc; ++i) {
        const std::string_view a = argv[i];
        if (a == "--check-layout") {
            o.check_layout = true;
            continue;
        }
        std::filesystem::path* target = nullptr;
        if (a == "--xbe") target = &o.xbe;
        else if (a == "--data") target = &o.data, have_data = true;
        else if (a == "--userdata") target = &o.userdata;
        else if (a == "--log") target = &o.log_file;
        else if (a == "--symbols") target = &o.symbols;
        if (!target) {
            err = "unknown argument " + std::string(a);
            return std::nullopt;
        }
        if (i + 1 >= argc) {
            err = std::string(a) + " needs a value";
            return std::nullopt;
        }
        *target = argv[++i];
    }
    if (!o.check_layout && o.xbe.empty()) {
        err = "--xbe is required";
        return std::nullopt;
    }
    if (!have_data) o.data = o.xbe.parent_path();
    return o;
}

std::filesystem::path exe_dir() {
    wchar_t buf[MAX_PATH];
    const DWORD n = GetModuleFileNameW(nullptr, buf, MAX_PATH);
    return std::filesystem::path(std::wstring(buf, n)).parent_path();
}

}  // namespace host
```

`host/runtime/crash.h`:
```cpp
#pragma once
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <vector>

namespace host::symbols {
class SymbolDb;
}

namespace host::runtime {

// Return addresses found by following saved EBP links from `ebp`. Stops at max_frames, a null or
// unreadable frame, or a frame pointer that does not increase.
std::vector<uint32_t> walk_ebp_chain(uint32_t ebp, size_t max_frames);

// Installs an unhandled-exception filter (spec §6.5) that logs the exception, registers and a
// symbolized stack through `syms` (may be null), then writes a minidump to `dump_path`.
void install_crash_handler(const symbols::SymbolDb* syms, std::filesystem::path dump_path);

}  // namespace host::runtime
```

`host/runtime/crash.cpp`:
```cpp
#include "runtime/crash.h"

#include <windows.h>
// dbghelp.h must come after windows.h.
#include <dbghelp.h>

#include "log.h"
#include "symbols/symbol_db.h"

namespace host::runtime {
namespace {

const symbols::SymbolDb* g_syms = nullptr;
std::filesystem::path g_dump_path;

bool readable(uint32_t addr, size_t n) {
    if (addr == 0) return false;
    MEMORY_BASIC_INFORMATION mbi{};
    if (!VirtualQuery(reinterpret_cast<const void*>(uintptr_t(addr)), &mbi, sizeof mbi)) return false;
    if (mbi.State != MEM_COMMIT || (mbi.Protect & (PAGE_NOACCESS | PAGE_GUARD))) return false;
    const uintptr_t end = uintptr_t(mbi.BaseAddress) + mbi.RegionSize;
    return uintptr_t(addr) + n <= end;
}

std::string describe(uint32_t addr) {
    return g_syms ? g_syms->describe(addr) : std::string("?");
}

LONG WINAPI crash_filter(EXCEPTION_POINTERS* ep) {
    const EXCEPTION_RECORD* rec = ep->ExceptionRecord;
    const CONTEXT* ctx = ep->ContextRecord;
    const uint32_t at = uint32_t(uintptr_t(rec->ExceptionAddress));
    log::write(log::Level::Error, "CRASH exception 0x%08lX at 0x%08X [%s]", rec->ExceptionCode, at, describe(at).c_str());
    if (rec->ExceptionCode == EXCEPTION_ACCESS_VIOLATION && rec->NumberParameters >= 2) {
        log::write(log::Level::Error, "  %s of address 0x%08X", rec->ExceptionInformation[0] ? "write" : "read",
                   uint32_t(rec->ExceptionInformation[1]));
    }
    log::write(log::Level::Error, "  eax=%08lX ebx=%08lX ecx=%08lX edx=%08lX esi=%08lX edi=%08lX", ctx->Eax, ctx->Ebx,
               ctx->Ecx, ctx->Edx, ctx->Esi, ctx->Edi);
    log::write(log::Level::Error, "  eip=%08lX esp=%08lX ebp=%08lX efl=%08lX", ctx->Eip, ctx->Esp, ctx->Ebp, ctx->EFlags);
    for (uint32_t ret : walk_ebp_chain(ctx->Ebp, 32)) {
        log::write(log::Level::Error, "  at 0x%08X [%s]", ret, describe(ret).c_str());
    }
    HANDLE f = CreateFileW(g_dump_path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (f != INVALID_HANDLE_VALUE) {
        MINIDUMP_EXCEPTION_INFORMATION mei{GetCurrentThreadId(), ep, FALSE};
        MiniDumpWriteDump(GetCurrentProcess(), GetCurrentProcessId(), f, MiniDumpNormal, &mei, nullptr, nullptr);
        CloseHandle(f);
        log::write(log::Level::Error, "  minidump written to %s", g_dump_path.string().c_str());
    }
    log::flush();
    return EXCEPTION_EXECUTE_HANDLER;
}

}  // namespace

std::vector<uint32_t> walk_ebp_chain(uint32_t ebp, size_t max_frames) {
    std::vector<uint32_t> out;
    while (out.size() < max_frames && readable(ebp, 8)) {
        const uint32_t next = *reinterpret_cast<const uint32_t*>(uintptr_t(ebp));
        const uint32_t ret = *reinterpret_cast<const uint32_t*>(uintptr_t(ebp) + 4);
        out.push_back(ret);
        if (next <= ebp) break;
        ebp = next;
    }
    return out;
}

void install_crash_handler(const symbols::SymbolDb* syms, std::filesystem::path dump_path) {
    g_syms = syms;
    g_dump_path = std::move(dump_path);
    SetUnhandledExceptionFilter(&crash_filter);
}

}  // namespace host::runtime
```

- [ ] **Step 4: Run tests to verify they pass**

Run `scripts/build.ps1 -Preset win-x86-debug`. Expected: all tests pass.

- [ ] **Step 5: Commit**

```bash
cd "/c/Users/jaylo/JSRF Decompilation" && git add host tests && git commit -m "Add logging, CLI parsing and crash handler

Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>"
```

## Task 14: Address-space reservation (spike) and section loader

**Files:**
- Create: `host/loader/va_span.h`, `host/loader/address_space.h`, `host/loader/address_space.cpp`, `host/loader/loader.h`, `host/loader/loader.cpp`, `host/reserve.cpp`, `tests/host/test_loader.cpp`
- Modify: `host/main.cpp` (replace), `host/CMakeLists.txt`, `tests/CMakeLists.txt`

**Interfaces:**
- Consumes: `xbe::Image` and `xbe::parse` (Task 7), `XbeBuilder` (Task 7 test helper), `parse_cli`, `exe_dir`, `kUsage` (Task 13).
- Produces (namespace `host::loader`):
```cpp
struct VaSpan { uint8_t* base = nullptr; uint32_t va = 0; uint32_t size = 0;
                uint8_t* ptr(uint32_t addr, uint32_t len) const; };   // nullptr when out of range
constexpr uint32_t kXbeLow = 0x00011000, kXbeHigh = 0x00288620, kReservationSize = 0x278000;
bool check_layout(const void* reservation, std::string& err);
VaSpan xbe_span();                                          // {kXbeLow as pointer, kXbeLow, kReservationSize}
bool map_sections(const xbe::Image& img, VaSpan dest, std::string& err);
```
- Produces: `extern "C" unsigned char jsrf_xbe_reservation[0x278000]`, defined **only** in the `jsrf` executable (`host/reserve.cpp`), and the ctest `layout_check` (`jsrf --check-layout`), which replaces `host_runs`.

**Why a spike:** spec §6.1 and R1. The array must start exactly at VA `0x11000`. The plan relies on MSVC putting `.text` first (RVA `0x1000`) and sorting grouped sections by their `$` suffix, so `.text$00xbe` comes before compiler code in `.text$mn`. Step 5 proves it at runtime.

- [ ] **Step 1: Write the failing loader test**

`tests/host/test_loader.cpp`:
```cpp
#include <doctest/doctest.h>

#include <vector>

#include "loader/loader.h"
#include "loader/va_span.h"
#include "xbe/xbe.h"
#include "xbe_builder.h"

using namespace host;

TEST_CASE("VaSpan maps only addresses inside its range") {
    std::vector<uint8_t> buf(0x100);
    const loader::VaSpan s{buf.data(), 0x11000, 0x100};
    CHECK(s.ptr(0x11000, 4) == buf.data());
    CHECK(s.ptr(0x110FC, 4) == buf.data() + 0xFC);
    CHECK(s.ptr(0x110FD, 4) == nullptr);
    CHECK(s.ptr(0x10FFF, 1) == nullptr);
}

TEST_CASE("map_sections copies raw data and zero-fills the virtual tail") {
    XbeBuilder b;
    b.section_virtual_size = 0x200;   // raw is 0x100: the second half must be zeroed
    const auto file = b.build();
    xbe::Image img;
    std::string err;
    REQUIRE_MESSAGE(xbe::parse(file, img, err), err);

    std::vector<uint8_t> mem(0x1000, 0xCC);
    REQUIRE_MESSAGE(loader::map_sections(img, {mem.data(), 0x11000, 0x1000}, err), err);
    for (size_t i = 0; i < 0x100; ++i) REQUIRE(mem[i] == file[0x1000 + i]);
    for (size_t i = 0x100; i < 0x200; ++i) REQUIRE(mem[i] == 0);
    CHECK(mem[0x200] == 0xCC);   // beyond the section: untouched
}

TEST_CASE("map_sections rejects sections outside the destination") {
    const auto file = XbeBuilder{}.build();
    xbe::Image img;
    std::string err;
    REQUIRE(xbe::parse(file, img, err));
    std::vector<uint8_t> mem(0x80);
    CHECK_FALSE(loader::map_sections(img, {mem.data(), 0x11000, 0x80}, err));
    CHECK(err.find(".text") != std::string::npos);
}
```

Append inside `if(JSRF_BUILD_HOST)` in `tests/CMakeLists.txt`:
```cmake
  target_sources(jsrf_tests PRIVATE host/test_loader.cpp)
```
Append to `host/CMakeLists.txt`:
```cmake
target_sources(jsrf_host_core PRIVATE loader/address_space.cpp loader/loader.cpp)
```

- [ ] **Step 2: Run to verify it fails**

Run `scripts/build.ps1 -Preset win-x86-debug`. Expected: the build fails because the `loader/*` headers are missing.

- [ ] **Step 3: Implement the loader pieces**

`host/loader/va_span.h`:
```cpp
#pragma once
#include <cstdint>

namespace host::loader {

// A view of guest virtual addresses [va, va + size) backed by host memory at `base`.
// In jsrf.exe base == (uint8_t*)va; tests use ordinary buffers.
struct VaSpan {
    uint8_t* base = nullptr;
    uint32_t va = 0;
    uint32_t size = 0;

    uint8_t* ptr(uint32_t addr, uint32_t len) const {
        if (addr < va || uint64_t(addr) + len > uint64_t(va) + size) return nullptr;
        return base + (addr - va);
    }
};

}  // namespace host::loader
```

`host/loader/address_space.h`:
```cpp
#pragma once
#include <cstdint>
#include <string>

#include "loader/va_span.h"

namespace host::loader {

constexpr uint32_t kXbeLow = 0x00011000;           // first XBE section
constexpr uint32_t kXbeHigh = 0x00288620;          // end of the last XBE section
constexpr uint32_t kReservationSize = 0x278000;    // kXbeHigh - kXbeLow rounded up to a page

// Verifies that `reservation` (jsrf.exe's .text$00xbe array) starts at kXbeLow and that
// [kXbeLow, kXbeHigh) is committed, image-backed and writable+executable (spec §6.1).
bool check_layout(const void* reservation, std::string& err);

// The guest range [kXbeLow, kXbeLow + kReservationSize) as an identity-mapped VaSpan.
VaSpan xbe_span();

}  // namespace host::loader
```

`host/loader/address_space.cpp`:
```cpp
#include "loader/address_space.h"

#include <windows.h>

#include "symbols/csv.h"

namespace host::loader {

bool check_layout(const void* reservation, std::string& err) {
    if (uintptr_t(reservation) != kXbeLow) {
        err = "reservation array is at " + symbols::hex8(uint32_t(uintptr_t(reservation))) + ", expected " +
              symbols::hex8(kXbeLow) + " (linker did not place .text$00xbe first)";
        return false;
    }
    uintptr_t a = kXbeLow;
    while (a < kXbeHigh) {
        MEMORY_BASIC_INFORMATION mbi{};
        if (!VirtualQuery(reinterpret_cast<const void*>(a), &mbi, sizeof mbi)) {
            err = "VirtualQuery failed at " + symbols::hex8(uint32_t(a));
            return false;
        }
        const DWORD p = mbi.Protect;
        const bool rwx = p == PAGE_EXECUTE_READWRITE || p == PAGE_EXECUTE_WRITECOPY;
        if (mbi.State != MEM_COMMIT || mbi.Type != MEM_IMAGE || !rwx) {
            err = "region at " + symbols::hex8(uint32_t(a)) + " is not committed RWX image memory (protect " +
                  symbols::hex8(p) + ")";
            return false;
        }
        a = uintptr_t(mbi.BaseAddress) + mbi.RegionSize;
    }
    return true;
}

VaSpan xbe_span() {
    return {reinterpret_cast<uint8_t*>(uintptr_t(kXbeLow)), kXbeLow, kReservationSize};
}

}  // namespace host::loader
```

`host/loader/loader.h`:
```cpp
#pragma once
#include <string>

#include "loader/va_span.h"
#include "xbe/xbe.h"

namespace host::loader {

// Copies every section's raw data to its virtual address in `dest` and zero-fills
// [raw_size, virtual_size). All sections are mapped, preload or not (spec §6.2 step 2).
bool map_sections(const xbe::Image& img, VaSpan dest, std::string& err);

}  // namespace host::loader
```

`host/loader/loader.cpp`:
```cpp
#include "loader/loader.h"

#include <algorithm>
#include <cstring>

#include "symbols/csv.h"

namespace host::loader {

bool map_sections(const xbe::Image& img, VaSpan dest, std::string& err) {
    for (const xbe::Section& s : img.sections) {
        uint8_t* p = dest.ptr(s.virtual_address, s.virtual_size);
        if (!p) {
            err = "section " + s.name + " (" + symbols::hex8(s.virtual_address) + " + " + symbols::hex8(s.virtual_size) +
                  ") is outside the reserved range";
            return false;
        }
        const uint32_t n = std::min(s.raw_size, s.virtual_size);
        std::memcpy(p, img.file.data() + s.raw_address, n);
        std::memset(p + n, 0, s.virtual_size - n);
    }
    return true;
}

}  // namespace host::loader
```

- [ ] **Step 4: Run tests to verify they pass**

Run `scripts/build.ps1 -Preset win-x86-debug`. Expected: all tests pass.

- [ ] **Step 5: Spike: reservation array and `--check-layout`**

`host/reserve.cpp`:
```cpp
// The XBE's sections are mapped into this array. It lives in .text$00xbe, which sorts before compiler
// code (.text$mn), so with jsrf.exe based at 0x10000 it starts at VA 0x11000 (spec §6.1, §12.2).
// Only the jsrf executable links this file; tests must not.
#pragma section(".text$00xbe", read, execute)
extern "C" __declspec(allocate(".text$00xbe")) unsigned char jsrf_xbe_reservation[0x278000] = {0};
```

Replace `host/main.cpp` with:
```cpp
#include <cstdio>

#include "cli.h"
#include "loader/address_space.h"

extern "C" unsigned char jsrf_xbe_reservation[];

int main(int argc, char** argv) {
    std::string err;
    const auto opts = host::parse_cli(argc, argv, host::exe_dir(), err);
    if (!opts) {
        std::fprintf(stderr, "jsrf: %s\n%s", err.c_str(), host::kUsage);
        return 2;
    }
    if (opts->check_layout) {
        if (!host::loader::check_layout(jsrf_xbe_reservation, err)) {
            std::fprintf(stderr, "jsrf: layout check failed: %s\n", err.c_str());
            return 1;
        }
        std::puts("layout OK");
        return 0;
    }
    std::fputs("jsrf: boot not implemented yet\n", stderr);
    return 3;
}
```

In `host/CMakeLists.txt`, replace the three lines starting at `add_executable(jsrf main.cpp)` with:
```cmake
add_executable(jsrf main.cpp reserve.cpp)
target_link_libraries(jsrf PRIVATE jsrf_host_core)
target_link_options(jsrf PRIVATE
  /BASE:0x10000 /FIXED /DYNAMICBASE:NO /LARGEADDRESSAWARE /SAFESEH:NO /INCREMENTAL:NO /SECTION:.text,ERW)
add_custom_command(TARGET jsrf POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_SOURCE_DIR}/symbols $<TARGET_FILE_DIR:jsrf>/symbols)
add_test(NAME layout_check COMMAND jsrf --check-layout)
```

Run `scripts/build.ps1 -Preset win-x86-debug` and also `-Preset win-x86-release`. Expected in both: `layout_check` passes and the binary prints `layout OK`.

**If `layout_check` fails:**
1. Read the error. "reservation array is at 0x..." means something sorted before `.text$00xbe`.
2. Add `/MAP:${CMAKE_BINARY_DIR}/jsrf.map` to `target_link_options`, rebuild, and look at the `.text` group entries listed before `.text$00xbe` in the map file.
3. If another `.text$` group precedes it, rename the section in `reserve.cpp` (both the `#pragma section` and the `allocate`) so it sorts first. ASCII order: `!` < digits < uppercase < lowercase, so for example use `.text$!xbe`. Rebuild.
4. If `.text` itself is not the first section, or the protection check fails, **stop and report the map-file evidence to the user** before trying anything else. Spec R1 lists the stub-exe + DLL fallback, and that changes the build structure.

- [ ] **Step 6: Commit**

```bash
cd "/c/Users/jaylo/JSRF Decompilation" && git add host tests && git commit -m "Reserve the XBE address range in jsrf.exe and add the section loader

Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>"
```

## Task 15: Kernel thunk patching, XDK redirects, and `fs:` rewrite application

**Files:**
- Create: `host/loader/kernel_thunks.h`, `host/loader/kernel_thunks.cpp`, `host/patch/redirect.h`, `host/patch/redirect.cpp`, `tests/host/test_patching.cpp`
- Modify: `host/CMakeLists.txt`, `tests/CMakeLists.txt`

**Interfaces:**
- Consumes:
  - From Task 6: `xkrnl::find_kernel_export`, `ExportKind`.
  - From Tasks 9–11: `TrapTable`, `TrapInfo`, `TrapKind`, `set_trap_handler`, `ExecArena`, `encode_rel32`, `write_with_nops`, `rewrite_fs_site`, `fake_kpcr_tls_slot`, `set_current_fake_kpcr`.
  - From Task 8: `symbols::XdkSym`, `symbols::FsAccess`, `symbols::hex8`.
  - From Task 14: `loader::VaSpan`.
- Produces (namespace `host::loader`):
```cpp
struct KernelData { std::vector<std::unique_ptr<uint8_t[]>> blocks; };   // zeroed data-export storage
bool patch_kernel_thunks(VaSpan mem, uint32_t thunk_va, patch::TrapTable& traps, KernelData& data,
                         size_t& patched, std::string& err);
```
- Produces (namespace `host::patch`):
```cpp
std::set<uint32_t> redirect_targets(const std::vector<symbols::XdkSym>& xdk);   // addresses with redirect=yes
bool apply_fs_rewrites(const std::vector<symbols::FsAccess>& sites, const std::set<uint32_t>& redirected,
                       loader::VaSpan mem, ExecArena& arena, uint32_t tls_slot, size_t& rewritten, std::string& err);
bool apply_xdk_redirects(const std::vector<symbols::XdkSym>& xdk, loader::VaSpan mem, TrapTable& traps,
                         std::string& err);
```
- **Order at boot:** `apply_fs_rewrites`, then `apply_xdk_redirects`, then `patch_kernel_thunks`. `fs:` sites inside redirected functions are skipped, so the two patch passes never overlap.

- [ ] **Step 1: Write the failing tests**

`tests/host/test_patching.cpp`:
```cpp
#include <doctest/doctest.h>

#include <cstring>
#include <vector>

#include "loader/kernel_thunks.h"
#include "patch/exec_arena.h"
#include "patch/redirect.h"
#include "patch/trap.h"
#include "runtime/fs_tls.h"

using namespace host;

namespace {
uint32_t g_id = 0xFFFFFFFF;
void record(uint32_t id, uint32_t) {
    g_id = id;
}
uint32_t rd(const uint8_t* p) {
    uint32_t v = 0;
    std::memcpy(&v, p, 4);
    return v;
}
void wr(uint8_t* p, uint32_t v) {
    std::memcpy(p, &v, 4);
}
}  // namespace

TEST_CASE("patch_kernel_thunks swaps ordinals for trap stubs and data storage") {
    patch::ExecArena arena;
    patch::TrapTable traps(arena);
    std::vector<uint8_t> mem(0x100, 0);
    const loader::VaSpan span{mem.data(), 0x11000, 0x100};
    wr(&mem[0x40], 0x800000BB);   // NtClose (function)
    wr(&mem[0x44], 0x8000009C);   // KeTickCount (data)
    wr(&mem[0x48], 0);
    loader::KernelData data;
    size_t patched = 0;
    std::string err;
    REQUIRE_MESSAGE(loader::patch_kernel_thunks(span, 0x11040, traps, data, patched, err), err);
    CHECK(patched == 2);
    REQUIRE(traps.size() == 1);
    CHECK(traps.info(0).kind == patch::TrapKind::Kernel);
    CHECK(traps.info(0).name == "NtClose");
    CHECK(traps.info(0).value == 187);
    CHECK((rd(&mem[0x40]) & 0x80000000u) == 0);   // now a stub address, not an ordinal
    const auto* tick = reinterpret_cast<const uint8_t*>(uintptr_t(rd(&mem[0x44])));
    REQUIRE(data.blocks.size() == 1);
    CHECK(tick == data.blocks[0].get());
    CHECK(rd(tick) == 0);

    wr(&mem[0x40], 0x80000005);   // ordinal 5 is not imported by JSRF
    CHECK_FALSE(loader::patch_kernel_thunks(span, 0x11040, traps, data, patched, err));
    CHECK(err.find("unknown kernel ordinal 5") != std::string::npos);
    wr(&mem[0x40], 0x00401000);   // no high bit: already patched / not a thunk
    CHECK_FALSE(loader::patch_kernel_thunks(span, 0x11040, traps, data, patched, err));
}

TEST_CASE("apply_xdk_redirects verifies prologues and jumps into traps") {
    patch::ExecArena arena;
    patch::TrapTable traps(arena);
    uint8_t* code = arena.alloc(0x20);
    const uint32_t va = uint32_t(uintptr_t(code));
    const uint8_t prologue[5] = {0x55, 0x8B, 0xEC, 0x83, 0xEC};
    std::memcpy(code, prologue, 5);
    const loader::VaSpan span{code, va, 0x20};
    std::vector<symbols::XdkSym> xdk = {
        {va, "D3DDevice_Swap", "D3D8", "stdcall", true, {0x55, 0x8B, 0xEC, 0x83, 0xEC}},
        {va + 0x10, "Internal", "D3D8", "unknown", false, {0x90, 0x90, 0x90, 0x90, 0x90}},
    };
    CHECK(patch::redirect_targets(xdk) == std::set<uint32_t>{va});
    std::string err;
    REQUIRE_MESSAGE(patch::apply_xdk_redirects(xdk, span, traps, err), err);
    CHECK(code[0] == 0xE9);
    REQUIRE(traps.size() == 1);
    CHECK(traps.info(0).name == "D3DDevice_Swap");
    CHECK(traps.info(0).value == va);

    patch::set_trap_handler(&record);
    g_id = 0xFFFFFFFF;
    reinterpret_cast<void(__cdecl*)()>(code)();   // jmp -> stub -> handler -> back here
    CHECK(g_id == 0);
    patch::set_trap_handler(nullptr);

    // A second pass sees E9 instead of the prologue and must refuse.
    CHECK_FALSE(patch::apply_xdk_redirects(xdk, span, traps, err));
    CHECK(err.find("prologue mismatch") != std::string::npos);
}

TEST_CASE("apply_fs_rewrites rewrites kpcr sites, skips tib and redirected, rejects stray dynamic") {
    patch::ExecArena arena;
    uint8_t* code = arena.alloc(0x40);
    const uint32_t va = uint32_t(uintptr_t(code));
    const uint8_t load28[7] = {0x64, 0xA1, 0x28, 0, 0, 0, 0xC3};   // mov eax, fs:[0x28]; ret
    const uint8_t push0[7] = {0x64, 0xFF, 0x35, 0, 0, 0, 0};       // push fs:[0] (tib)
    std::memcpy(code, load28, 7);
    std::memcpy(code + 0x10, push0, 7);
    std::memcpy(code + 0x20, load28, 7);                           // inside a "redirected" function
    const loader::VaSpan span{code, va, 0x40};
    auto site = [&](uint32_t off, const uint8_t* b, uint32_t len, int64_t disp, uint32_t func, const char* cls) {
        symbols::FsAccess a;
        a.address = va + off;
        a.length = len;
        a.bytes.assign(b, b + len);
        a.fs_offset = disp;
        a.function_address = func;
        a.cls = cls;
        return a;
    };
    std::vector<symbols::FsAccess> sites = {
        site(0x00, load28, 6, 0x28, va, "kpcr"),
        site(0x10, push0, 7, 0, va + 0x10, "tib"),
        site(0x20, load28, 6, 0x28, va + 0x20, "kpcr"),
    };
    const std::set<uint32_t> redirected = {va + 0x20};
    size_t n = 0;
    std::string err;
    REQUIRE_MESSAGE(patch::apply_fs_rewrites(sites, redirected, span, arena, runtime::fake_kpcr_tls_slot(), n, err), err);
    CHECK(n == 1);
    CHECK(code[0x00] == 0xE8);                          // rewritten
    CHECK(std::memcmp(code + 0x10, push0, 7) == 0);     // tib: untouched
    CHECK(std::memcmp(code + 0x20, load28, 7) == 0);    // redirected function: untouched

    alignas(16) static uint8_t kpcr[0x100] = {};
    wr(kpcr + 0x28, 0x600DF00D);
    runtime::set_current_fake_kpcr(kpcr);
    CHECK(reinterpret_cast<uint32_t(__cdecl*)()>(code)() == 0x600DF00D);

    std::vector<symbols::FsAccess> stray = {site(0x30, push0, 7, -1, 0, "dynamic")};
    CHECK_FALSE(patch::apply_fs_rewrites(stray, {}, span, arena, runtime::fake_kpcr_tls_slot(), n, err));
    CHECK(err.find("dynamic") != std::string::npos);
}
```

Append inside `if(JSRF_BUILD_HOST)` in `tests/CMakeLists.txt`:
```cmake
  target_sources(jsrf_tests PRIVATE host/test_patching.cpp)
```
Append to `host/CMakeLists.txt`:
```cmake
target_sources(jsrf_host_core PRIVATE loader/kernel_thunks.cpp patch/redirect.cpp)
```

- [ ] **Step 2: Run to verify it fails**

Run `scripts/build.ps1 -Preset win-x86-debug`. Expected: the build fails because `loader/kernel_thunks.h` and `patch/redirect.h` are missing.

- [ ] **Step 3: Implement**

`host/loader/kernel_thunks.h`:
```cpp
#pragma once
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "loader/va_span.h"
#include "patch/trap.h"

namespace host::loader {

// Zeroed storage for kernel data exports (KeTickCount, XboxHardwareInfo, ...). Must outlive the game.
struct KernelData {
    std::vector<std::unique_ptr<uint8_t[]>> blocks;
};

// Walks the thunk table at thunk_va until a zero entry. Each `0x80000000 | ordinal` entry becomes the
// address of a kernel trap stub (functions) or of zeroed storage (data) (spec §6.2 step 3).
// Fails on ordinals missing from the xkrnl table and on entries without the high bit.
bool patch_kernel_thunks(VaSpan mem, uint32_t thunk_va, patch::TrapTable& traps, KernelData& data, size_t& patched,
                         std::string& err);

}  // namespace host::loader
```

`host/loader/kernel_thunks.cpp`:
```cpp
#include "loader/kernel_thunks.h"

#include <cstring>

#include <xkrnl/exports.h>
#include "symbols/csv.h"

namespace host::loader {

bool patch_kernel_thunks(VaSpan mem, uint32_t thunk_va, patch::TrapTable& traps, KernelData& data, size_t& patched,
                         std::string& err) {
    patched = 0;
    for (uint32_t slot = 0; slot < 1024; ++slot) {
        uint8_t* p = mem.ptr(thunk_va + 4 * slot, 4);
        if (!p) {
            err = "kernel thunk slot " + std::to_string(slot) + " is outside the mapped image";
            return false;
        }
        uint32_t v = 0;
        std::memcpy(&v, p, 4);
        if (v == 0) return true;
        if (!(v & 0x80000000u)) {
            err = "kernel thunk slot " + std::to_string(slot) + " holds " + symbols::hex8(v) +
                  ", not an ordinal import (already patched?)";
            return false;
        }
        const uint32_t ordinal = v & 0x7FFFFFFFu;
        const xkrnl::KernelExport* e = xkrnl::find_kernel_export(ordinal);
        if (!e) {
            err = "unknown kernel ordinal " + std::to_string(ordinal) + " in thunk slot " + std::to_string(slot);
            return false;
        }
        uint32_t target = 0;
        if (e->kind == xkrnl::ExportKind::Function) {
            target = traps.make_stub({patch::TrapKind::Kernel, e->name, ordinal});
        } else {
            data.blocks.push_back(std::make_unique<uint8_t[]>(e->data_size));   // value-initialized: zeroed
            target = uint32_t(uintptr_t(data.blocks.back().get()));
        }
        std::memcpy(p, &target, 4);
        ++patched;
    }
    err = "kernel thunk table has no terminator within 1024 slots";
    return false;
}

}  // namespace host::loader
```

`host/patch/redirect.h`:
```cpp
#pragma once
#include <cstddef>
#include <cstdint>
#include <set>
#include <string>
#include <vector>

#include "loader/va_span.h"
#include "patch/exec_arena.h"
#include "patch/trap.h"
#include "symbols/symbol_db.h"

namespace host::patch {

// Entry addresses of every xdk.csv row with redirect=yes.
std::set<uint32_t> redirect_targets(const std::vector<symbols::XdkSym>& xdk);

// Rewrites every class=kpcr site whose function is not in `redirected` (spec §6.2 step 5) after
// checking its bytes. Fails, listing them, on class=dynamic sites outside redirected functions.
bool apply_fs_rewrites(const std::vector<symbols::FsAccess>& sites, const std::set<uint32_t>& redirected,
                       loader::VaSpan mem, ExecArena& arena, uint32_t tls_slot, size_t& rewritten, std::string& err);

// For each redirect=yes row: verifies the prologue bytes, then writes JMP rel32 to a new Xdk trap
// stub (spec §6.2 step 4).
bool apply_xdk_redirects(const std::vector<symbols::XdkSym>& xdk, loader::VaSpan mem, TrapTable& traps,
                         std::string& err);

}  // namespace host::patch
```

`host/patch/redirect.cpp`:
```cpp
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

}  // namespace

std::set<uint32_t> redirect_targets(const std::vector<symbols::XdkSym>& xdk) {
    std::set<uint32_t> out;
    for (const auto& x : xdk) {
        if (x.redirect) out.insert(x.address);
    }
    return out;
}

bool apply_fs_rewrites(const std::vector<symbols::FsAccess>& sites, const std::set<uint32_t>& redirected,
                       loader::VaSpan mem, ExecArena& arena, uint32_t tls_slot, size_t& rewritten, std::string& err) {
    rewritten = 0;
    std::string dynamic;
    for (const auto& s : sites) {
        if (s.cls == "tib" || redirected.count(s.function_address)) continue;
        if (s.cls == "dynamic") {
            dynamic += " " + symbols::hex8(s.address);
            continue;
        }
        uint8_t* p = mem.ptr(s.address, s.length);
        if (!p) {
            err = "fs: site " + symbols::hex8(s.address) + " is outside the mapped image";
            return false;
        }
        if (s.bytes.size() != s.length || std::memcmp(p, s.bytes.data(), s.length) != 0) {
            err = "fs: site " + symbols::hex8(s.address) + " bytes mismatch: expected " +
                  hex_bytes(s.bytes.data(), s.bytes.size()) + ", found " + hex_bytes(p, s.length);
            return false;
        }
        if (!rewrite_fs_site(p, s.length, arena, tls_slot, err)) return false;
        ++rewritten;
    }
    if (!dynamic.empty()) {
        err = "register-relative (dynamic) fs: accesses outside redirected functions:" + dynamic;
        return false;
    }
    return true;
}

bool apply_xdk_redirects(const std::vector<symbols::XdkSym>& xdk, loader::VaSpan mem, TrapTable& traps,
                         std::string& err) {
    for (const auto& x : xdk) {
        if (!x.redirect) continue;
        uint8_t* p = mem.ptr(x.address, uint32_t(x.prologue.size()));
        if (!p || x.prologue.size() < 5) {
            err = "XDK function " + x.name + " at " + symbols::hex8(x.address) + " cannot be patched";
            return false;
        }
        if (std::memcmp(p, x.prologue.data(), x.prologue.size()) != 0) {
            err = "prologue mismatch at " + symbols::hex8(x.address) + " (" + x.name + "): expected " +
                  hex_bytes(x.prologue.data(), x.prologue.size()) + ", found " + hex_bytes(p, x.prologue.size());
            return false;
        }
        const uint32_t stub = traps.make_stub({TrapKind::Xdk, x.name, x.address});
        const auto jmp = encode_rel32(kOpJmpRel32, uintptr_t(p), stub);
        write_with_nops(p, jmp, jmp.size());
        flush_icache(p, jmp.size());
    }
    return true;
}

}  // namespace host::patch
```

- [ ] **Step 4: Run tests to verify they pass**

Run `scripts/build.ps1 -Preset win-x86-debug`. Expected: all tests pass.

- [ ] **Step 5: Commit**

```bash
cd "/c/Users/jaylo/JSRF Decompilation" && git add host tests && git commit -m "Patch kernel thunks, redirect XDK entry points, apply fs: rewrites

Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>"
```

## Task 16: Boot orchestration, first-trap integration test, golden file

**Files:**
- Create: `host/boot.h`, `host/boot.cpp`, `tests/integration/test_m1_boot.cpp`, `tests/golden/m1_first_trap.txt`
- Modify: `host/main.cpp`, `host/CMakeLists.txt`, `tests/CMakeLists.txt`

**Interfaces:**
- Consumes: every earlier host unit:
  - `read_file`, `xbe::parse`, `SymbolDb`
  - `check_layout`, `xbe_span`, `map_sections`
  - `ExecArena`, `TrapTable`, `set_trap_handler`, `format_trap`
  - `redirect_targets`, `apply_fs_rewrites`, `apply_xdk_redirects`, `patch_kernel_thunks`, `KernelData`
  - `fake_kpcr_tls_slot`, `XboxThread`, `init_xbox_thread`
  - `install_crash_handler`, `log::*`, `Options`
- Produces:
  - `int host::boot(const Options& opts, const void* reservation)`, which returns the process exit code. Traps exit with `0x7A` from inside the handler.
  - The ctest `integration` (runs only when `JSRF_XBE` is set).

**Boot order** (spec §6.2):
1. log init
2. read + parse the XBE
3. certificate check: title `0x5345000A`, version `1`
4. load symbols
5. layout check
6. map sections
7. `fs:` rewrites
8. XDK redirects
9. kernel thunks
10. crash handler
11. entry thread

**Entry thread:**
- It sets up its fake KPCR, then calls the entry as `void(__cdecl*)()`. The entry at `0x148023` ends in a plain `RET`.
- Its stack reserve is `max(header stack_size, 0x40000)`. The header asks for 64 KB, and host code (logging, the trap handler) runs on the same stack. Spec §6.2 step 7 allows raising it.

- [ ] **Step 1: Write the failing integration test**

`tests/integration/test_m1_boot.cpp`:
```cpp
#include <doctest/doctest.h>
#include <windows.h>

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

namespace fs = std::filesystem;

namespace {

std::string read_all(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    std::stringstream s;
    s << f.rdbuf();
    return s.str();
}

std::string trim(std::string s) {
    while (!s.empty() && (s.back() == '\n' || s.back() == '\r' || s.back() == ' ')) s.pop_back();
    return s;
}

// The log text from "TRAP " to the end of that line (drops the "[ms][tid] ERROR: " prefix).
std::string first_trap_line(const std::string& log) {
    const auto pos = log.find("TRAP ");
    if (pos == std::string::npos) return {};
    return trim(log.substr(pos, log.find('\n', pos) - pos));
}

DWORD run(std::wstring cmd) {
    STARTUPINFOW si{};
    si.cb = sizeof si;
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi))
        return 0xFFFFFFFF;
    if (WaitForSingleObject(pi.hProcess, 60000) != WAIT_OBJECT_0) TerminateProcess(pi.hProcess, 0xDEAD);
    DWORD code = 0;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return code;
}

}  // namespace

TEST_CASE("M1: jsrf.exe reaches the same first trap on 5 consecutive runs") {
    const char* xbe = std::getenv("JSRF_XBE");
    if (!xbe) {
        MESSAGE("JSRF_XBE not set; skipping");
        return;
    }
    const fs::path golden = fs::path(JSRF_SOURCE_DIR) / "tests" / "golden" / "m1_first_trap.txt";
    const std::string expected = fs::exists(golden) ? trim(read_all(golden)) : std::string();
    const fs::path log = fs::temp_directory_path() / "jsrf_m1_boot.log";
    for (int i = 0; i < 5; ++i) {
        fs::remove(log);
        const DWORD code = run(L"\"" + fs::path(JSRF_HOST_EXE).wstring() + L"\" --xbe \"" + fs::path(xbe).wstring() +
                               L"\" --log \"" + log.wstring() + L"\"");
        const std::string text = read_all(log);
        const std::string line = first_trap_line(text);
        INFO("run ", i, ", exit code ", code, ", log:\n", text);
        CHECK(text.find("CRASH") == std::string::npos);
        CHECK(code == 0x7A);
        REQUIRE_MESSAGE(!expected.empty(), "tests/golden/m1_first_trap.txt is missing; first trap line was: ", line);
        CHECK(line == expected);
    }
}
```

Append to `tests/CMakeLists.txt` (outside the existing `if` block):
```cmake
if(JSRF_BUILD_HOST)
  add_executable(jsrf_integration_tests test_main.cpp integration/test_m1_boot.cpp)
  target_link_libraries(jsrf_integration_tests PRIVATE doctest)
  target_compile_features(jsrf_integration_tests PRIVATE cxx_std_20)
  target_compile_definitions(jsrf_integration_tests PRIVATE
    JSRF_SOURCE_DIR="${CMAKE_SOURCE_DIR}" JSRF_HOST_EXE="$<TARGET_FILE:jsrf>")
  add_dependencies(jsrf_integration_tests jsrf)
  add_test(NAME integration COMMAND jsrf_integration_tests)
endif()
```

Run:
```powershell
& "C:\Users\jaylo\JSRF Decompilation\scripts\build.ps1" -Preset win-x86-debug -Xbe "C:\Users\jaylo\Desktop\JSRF - Jet Set Radio Future (USA).xiso\default.xbe"
```
Expected: `integration` fails. `jsrf.exe` exits with `3` ("boot not implemented yet"), so `code == 0x7A` fails.

- [ ] **Step 2: Implement boot**

`host/boot.h`:
```cpp
#pragma once
#include "cli.h"

namespace host {

// Loads, patches and starts the XBE (spec §6.2). Returns the process exit code; a trap exits the
// process with 0x7A from inside the trap handler. `reservation` is jsrf.exe's .text$00xbe array.
int boot(const Options& opts, const void* reservation);

}  // namespace host
```

`host/boot.cpp`:
```cpp
#include "boot.h"

#include <windows.h>

#include <algorithm>
#include <cstdio>
#include <memory>

#include "loader/address_space.h"
#include "loader/kernel_thunks.h"
#include "loader/loader.h"
#include "log.h"
#include "patch/exec_arena.h"
#include "patch/redirect.h"
#include "patch/trap.h"
#include "runtime/crash.h"
#include "runtime/fs_tls.h"
#include "runtime/xthread.h"
#include "symbols/csv.h"
#include "symbols/symbol_db.h"
#include "util/file.h"
#include "xbe/xbe.h"

namespace host {
namespace {

constexpr uint32_t kExpectedTitleId = 0x5345000A;  // Jet Set Radio Future (NTSC-U), spec §4
constexpr uint32_t kExpectedVersion = 1;
constexpr UINT kTrapExitCode = 0x7A;
constexpr uint32_t kMinEntryStack = 0x40000;

const symbols::SymbolDb* g_syms = nullptr;
const patch::TrapTable* g_traps = nullptr;

void on_trap(uint32_t id, uint32_t return_address) {
    log::write(log::Level::Error, "%s", patch::format_trap(g_traps->info(id), return_address, g_syms).c_str());
    log::flush();
    if (IsDebuggerPresent()) __debugbreak();
    ExitProcess(kTrapExitCode);
}

std::string describe_cert(const xbe::Certificate& c) {
    return "title " + symbols::hex8(c.title_id) + " version " + std::to_string(c.version) + " region " +
           std::to_string(c.region);
}

struct EntryContext {
    const xbe::Image* img = nullptr;
    runtime::XboxThread* thread = nullptr;
    std::string err;
};

DWORD WINAPI entry_thread(LPVOID param) {
    auto* ctx = static_cast<EntryContext*>(param);
    const xbe::Image& img = *ctx->img;
    std::span<const uint8_t> tls_template;
    if (img.tls) tls_template = img.bytes_at(img.tls->raw_start, img.tls->raw_end - img.tls->raw_start);
    if (!runtime::init_xbox_thread(*ctx->thread, img.tls ? &*img.tls : nullptr, tls_template, ctx->err)) return 1;
    log::write(log::Level::Info, "calling XBE entry point %s", symbols::hex8(img.entry_point).c_str());
    reinterpret_cast<void(__cdecl*)()>(uintptr_t(img.entry_point))();
    log::write(log::Level::Info, "XBE entry point returned");
    return 0;
}

}  // namespace

int boot(const Options& o, const void* reservation) {
    std::string err;
    if (!log::init(o.log_file, err)) {
        std::fprintf(stderr, "jsrf: %s\n", err.c_str());
        return 1;
    }
    auto fail = [](const std::string& msg) {
        log::write(log::Level::Error, "%s", msg.c_str());
        log::flush();
        return 1;
    };

    std::vector<uint8_t> file;
    if (!read_file(o.xbe, file, err)) return fail(err);
    xbe::Image img;
    if (!xbe::parse(file, img, err)) return fail("XBE: " + err);
    const std::string cert = describe_cert(img.cert);
    log::write(log::Level::Info, "XBE %s: %s, entry %s, kernel thunks %s%s", o.xbe.string().c_str(), cert.c_str(),
               symbols::hex8(img.entry_point).c_str(), symbols::hex8(img.kernel_thunk_address).c_str(),
               img.debug_keys ? " (debug keys)" : "");
    if (img.cert.title_id != kExpectedTitleId || img.cert.version != kExpectedVersion) {
        return fail("unsupported XBE (" + cert + "); this host targets JSRF NTSC-U, title 0x5345000A version 1");
    }

    symbols::SymbolDb syms;
    if (!syms.load(o.symbols, err)) return fail("symbols: " + err);
    if (!loader::check_layout(reservation, err)) return fail("address-space layout: " + err);

    const loader::VaSpan mem = loader::xbe_span();
    if (!loader::map_sections(img, mem, err)) return fail(err);

    patch::ExecArena arena;
    patch::TrapTable traps(arena);
    g_syms = &syms;
    g_traps = &traps;
    patch::set_trap_handler(&on_trap);

    const auto redirected = patch::redirect_targets(syms.xdk());
    size_t fs_sites = 0;
    if (!patch::apply_fs_rewrites(syms.fs_accesses(), redirected, mem, arena, runtime::fake_kpcr_tls_slot(), fs_sites,
                                  err))
        return fail(err + " (" + cert + ")");
    if (!patch::apply_xdk_redirects(syms.xdk(), mem, traps, err)) return fail(err + " (" + cert + ")");
    loader::KernelData kernel_data;
    size_t kernel_imports = 0;
    if (!loader::patch_kernel_thunks(mem, img.kernel_thunk_address, traps, kernel_data, kernel_imports, err))
        return fail(err + " (" + cert + ")");
    log::write(log::Level::Info, "patched %zu fs: sites, %zu XDK functions, %zu kernel imports", fs_sites,
               redirected.size(), kernel_imports);

    runtime::install_crash_handler(&syms, o.log_file.parent_path() / "jsrf-crash.dmp");

    auto thread = std::make_unique<runtime::XboxThread>();
    EntryContext ctx{&img, thread.get(), {}};
    const uint32_t stack = std::max(img.stack_size, kMinEntryStack);
    HANDLE h = CreateThread(nullptr, stack, &entry_thread, &ctx, STACK_SIZE_PARAM_IS_A_RESERVATION, nullptr);
    if (!h) return fail("CreateThread for the XBE entry point failed");
    WaitForSingleObject(h, INFINITE);
    DWORD code = 0;
    GetExitCodeThread(h, &code);
    CloseHandle(h);
    if (code != 0) return fail("XBE entry thread failed: " + ctx.err);
    log::flush();
    return 0;
}

}  // namespace host
```

In `host/main.cpp`, add `#include "boot.h"` and replace these two lines:
```cpp
    std::fputs("jsrf: boot not implemented yet\n", stderr);
    return 3;
```
with:
```cpp
    return host::boot(*opts, jsrf_xbe_reservation);
```

Append to `host/CMakeLists.txt`:
```cmake
target_sources(jsrf_host_core PRIVATE boot.cpp)
```

- [ ] **Step 3: Run once and capture the first trap**

Run the build command from Step 1. Expected: `integration` still fails, now with `tests/golden/m1_first_trap.txt is missing; first trap line was: TRAP ...`.

Check the printed log:
1. There are no `CRASH` lines.
2. The `patched ... fs: sites, ... XDK functions, 120 kernel imports` line is present.
3. The first `TRAP` line names a kernel import or an XDK function, called from inside the entry function chain (`xapi__FUN_00148023` or an XAPI function it calls). The most likely first trap is `CreateThread` (called from `0x0014805F`, return address `0x00148064`), or a kernel import that XAPI's `CreateThread` calls if `CreateThread` itself has `redirect=no`.

**If the run crashes instead of trapping:**
- The `CRASH` block names the faulting function. Use **superpowers:systematic-debugging**.
- The usual suspects are an unrewritten `fs:` form, which needs a `fs_accesses.csv` investigation, and code reading the XBE header page, which needs a `header_refs.csv` row.
- Don't write the golden file until the run traps cleanly.

Write the observed line, exactly as printed and with no trailing spaces, to `tests/golden/m1_first_trap.txt`, followed by a single LF.

- [ ] **Step 4: Verify 5 identical runs**

Run the same build command. Expected: all tests pass, including `integration` (5/5 runs exit `0x7A` with the golden line). Then run `scripts/build.ps1 -Preset win-x86-release -Xbe <same path>` and `-Preset win-x64-debug`. Expected: all pass. The x64 preset builds no host, so `integration` doesn't exist there.

- [ ] **Step 5: Commit**

```bash
cd "/c/Users/jaylo/JSRF Decompilation" && git add host tests && git commit -m "Boot the XBE to its first trap; add M1 integration test and golden

Co-Authored-By: Claude Opus 5.5 <noreply@anthropic.com>"
```

---

## Spec coverage map

| Spec item | Task(s) |
|---|---|
| §5.1 layout, §5.3 toolchain/presets/doctest | 1 |
| §12.1 Ghidra scripts and formats (`functions`, `kernel_imports`) | 2 |
| §12.1 `fs_accesses`, `header_refs` | 3 |
| §12.1 `xdk.csv` rules, overrides, coverage report | 4 |
| §12.1 gap filling, acceptance (determinism, coverage, no stray dynamic sites) | 5 |
| §12.2.4 xkrnl export table | 6 |
| §12.2.1 XBE parser (retail/debug keys, TLS, cert) | 7 |
| Symbol loading for the host | 8 |
| §6.2.4 JMP patcher, §6.3 traps | 9, 10, 15 |
| §6.2.5 `fs:` rewriting | 11, 15 |
| §6.2.6 fake KPCR/KTHREAD/TLS | 12 |
| §12.2.8 CLI and logging, §6.5 crash handling | 13 |
| §6.1 / §12.2.2 address-space reservation spike, §12.2.3 loader | 14 |
| §6.2.3 kernel thunks | 15 |
| §6.2.7 entry thread, §12.2 acceptance (golden, 5 runs, no crash, cert/byte mismatch refusal) | 16 |

