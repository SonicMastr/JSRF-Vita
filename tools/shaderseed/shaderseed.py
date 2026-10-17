"""Prepares the Vita's GLES2 shader cache on the PC, so the device never compiles a shader during play.

The device's program cache (libs/rhi/src/gles2/program_cache_vita.cpp) looks a program pair up by the FNV-1a 64 key of
its build's driver string and the pair's identity, and imports the record it finds instead of compiling. This tool
writes those records ahead of time. README "Preparing the Vita's shader cache offline" gives the whole procedure;
docs/superpowers/notes/2026-10-16-m16-offline-shader-seed.md the formats and the evidence behind each step.

  collect   gather identities: --shader-identities folders, cache records and warm-up plans (any driver)
  prepare   one record per identity under the target driver, into a seed folder:
              - reused: a record the device itself compiled for the same identity under another build of the same
                vitaGL revision and compiler settings (--reuse-from, --reuse-archive), re-keyed. Its binary is what
                the device's compiler and vitaGL's serializer wrote, byte for byte;
              - compiled: vitaGL's translator (build_translator.py) and the SDK's psp2cgc on the PC, then vitaGL's
                serializer rebuilt here (seedlib.assemble_binary). Valid and loadable, but psp2cgc 3.5 build 13276
                stamps its version and GUIDs into the GXP header, which the device's build 13225 does differently.
            With --fragment-optimization 3 (and a --tag that says so, spec M16-D15) each record's fragment stage is
            the O3 program wherever it binds exactly as the O1 one (seedlib.interface_differences).
  check     every record in a seed folder against the target driver: framing, key, identity, binary layout
  compare   records fetched from the device (scripts/vita_shader_seed.ps1 -Fetch) against the seed's, byte for byte

Identities and records hold generated source and programs for the game's shaders: keep every folder this tool reads or
writes outside the repository (AGENTS rule 3).
"""
import argparse
from concurrent.futures import ThreadPoolExecutor
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import time
import xml.etree.ElementTree as ET

sys.path.insert(0, str(Path(__file__).resolve().parent))
import seedlib  # noqa: E402

SDB_NAMESPACE = "{http://sce/sdb}"
# What vitaShaRK asks SceShaccCg for on the device, read from the device's own SDBs (association builds,
# notes 2026-10-16-m16-offline-shader-seed.md): CgFX on, warning level 0, O1, fast precision off, fast int on, and fast
# math on except for a strict NV2A vertex stage (context_vita.cpp shader_compiler_stage). -bestprecision clears fast
# math, so it comes first and the explicit choice after it. `optimization` is 1, the device's, except for the optimized
# fragment programs of prepare --fragment-optimization, which change nothing else.
def psp2cgc_arguments(profile, fast_math, cg, gxp, sdb, optimization=1):
    return ["-profile", profile, "-entry", "main", "-O%d" % optimization, "-fx", "-W0", "-bestprecision",
            "-fastmath" if fast_math else "-nofastmath", "-nocolor", "-xmlsdb", str(sdb), "-o", str(gxp), str(cg)]


def sha256(data):
    return hashlib.sha256(data).hexdigest()


def outside_repository(path):
    repository = Path(__file__).resolve().parents[2]
    resolved = Path(path).resolve()
    if resolved == repository or repository in resolved.parents:
        sys.exit("shaderseed: %s is inside the repository; game-derived files stay outside it" % path)
    return resolved


# prepare marks every seed folder it writes with this file. Runtime never reads records from a marked folder: a
# re-keyed record must not vouch for itself in a later run, whatever namespace that run targets.
SEED_MARKER = ".shaderseed"


def walk(folders, suffixes, exclude=(), skip_seeds=False):
    """Files under `folders` with one of `suffixes`, skipping the folders in `exclude` (resolved paths) and, with
    `skip_seeds`, every folder holding SEED_MARKER."""
    for folder in folders:
        for root, directories, names in os.walk(folder):
            if skip_seeds and SEED_MARKER in names:
                directories[:] = []
                continue
            directories[:] = [d for d in directories if Path(root, d).resolve() not in exclude]
            for name in sorted(names):
                if name.endswith(suffixes):
                    yield Path(root) / name


def identities_in(path):
    """The canonical identities a file holds: an --shader-identities file, a program record or a warm-up plan."""
    data = path.read_bytes()
    if not data.startswith(seedlib.RECORD_MAGIC):
        candidates = [data]
    else:
        try:
            _, identity, binary = seedlib.decode_record(data)
        except ValueError:
            return []
        candidates = [seedlib.decode_plan(binary).identity()] if identity == seedlib.PLAN_IDENTITY else [identity]
    out = []
    for identity in candidates:
        try:
            seedlib.parse_identity(identity)
            out.append(identity)
        except ValueError:
            pass   # an older identity format, which no current build asks for
    return out


def collect(args):
    out = outside_repository(args.out)
    out.mkdir(parents=True, exist_ok=True)
    found = {}
    for path in walk(args.sources, (".identity", ".bin", ".pending", ".attempted")):
        for identity in identities_in(path):
            found.setdefault(seedlib.identity_file_name(identity), identity)
    new = 0
    for name, identity in sorted(found.items()):
        target = out / name
        if not target.exists():
            target.write_bytes(identity)
            new += 1
    print("collect: %d identities found, %d new in %s" % (len(found), new, out))


class Runtime:
    """Records the device compiled itself (a runtime driver: no tag) that may be re-keyed (prepare --reuse-from)."""

    RUNTIME_DRIVER = re.compile(rb"vitaGL program format v1 ([0-9a-f]{64}) (shark O\d fastmath=\d fastprecision=\d "
                                rb"fastint=\d)")

    def __init__(self, folders, archives, compiler, exclude):
        self.binaries = {}   # identity -> {binary: set of archives}
        # `exclude`: this run's own seed and work folders, whose re-keyed records would otherwise vouch for themselves.
        for path in walk(folders, (".bin",), exclude, skip_seeds=True):
            try:
                driver, identity, binary = seedlib.decode_record(path.read_bytes())
            except ValueError:
                continue
            match = self.RUNTIME_DRIVER.fullmatch(driver)
            if not match or match.group(2).decode() != compiler or match.group(1).decode() not in archives:
                continue
            self.binaries.setdefault(identity, {}).setdefault(binary, set()).add(match.group(1).decode()[:8])

    def binary_for(self, identity, pair):
        """The one binary every allowed archive's device compile wrote for this identity, or (None, reason)."""
        found = self.binaries.get(identity)
        if not found:
            return None, "no device record"
        if len(found) != 1:
            return None, "device records disagree"
        binary, archives = next(iter(found.items()))
        highest, registers, (vertex, fragment) = seedlib.split_binary(binary)
        if seedlib.compiler_stamp(vertex[1]) != seedlib.DEVICE_COMPILER_STAMP or \
           seedlib.compiler_stamp(fragment[1]) != seedlib.DEVICE_COMPILER_STAMP:
            return None, "not the device compiler's output"
        # The binary must be exactly what vitaGL's serializer makes of its own two programs and this pair's bindings.
        rebuilt = seedlib.assemble_binary(*seedlib.attribute_registers(vertex[1], pair.attributes),
                                          (seedlib.matrix_indices(vertex[1], seedlib.glsl_matrix_uniforms(pair.vertex)),
                                           vertex[1]),
                                          (seedlib.matrix_indices(fragment[1],
                                                                  seedlib.glsl_matrix_uniforms(pair.fragment)),
                                           fragment[1]))
        if rebuilt != binary:
            return None, "binary is not vitaGL's serialization of its programs"
        return binary, sorted(archives)


def read_sdb(sdb, cg, gxp, profile, fast_math, optimization=1):
    """Checks psp2cgc's SDB (exact source, effective options, GUIDs) and returns the stage's matrix uniforms."""
    raw = sdb.read_bytes()
    if b"<!DOCTYPE" in raw or b"<!ENTITY" in raw:
        raise ValueError("unexpected SDB markup")
    if raw.split(b"<![CDATA[", 1)[1].split(b"]]>", 1)[0] != cg:
        raise ValueError("SDB source differs from the Cg compiled")
    tree = ET.fromstring(raw)
    options = {n.attrib["name"]: n.attrib["value"] for n in tree.iter(SDB_NAMESPACE + "option")}
    expected = {"profile": profile, "entryfunction": "main", "cgfx": "true", "optimizationlevel": str(optimization),
                "warninglevel": "0", "fastmath": "true" if fast_math else "false", "fastprecision": "false",
                "fastint": "true", "posinv": "false", "nostdlib": "false"}
    for name, value in expected.items():
        if options.get(name) != value:
            raise ValueError("SDB option %s is %s, not %s" % (name, options.get(name), value))
    guid = tree.find(SDB_NAMESPACE + "guid").attrib
    if (int(guid["bin"], 16), int(guid["src"], 16)) != tuple(int.from_bytes(gxp[o:o + 4], "little") for o in (12, 16)):
        raise ValueError("SDB GUIDs differ from the GXP's")
    # vitaGL's compile_shader lists SCE_SHACCCG_PARAMETERCLASS_MATRIX parameters: uniforms of a matrix type.
    return [n.attrib["name"].encode() for n in tree.iter()
            if n.tag in (SDB_NAMESPACE + "vardecl", SDB_NAMESPACE + "paramdecl")
            and n.attrib.get("storageclass") == "uniform" and re.fullmatch(r"(float|half|fixed)\dx\d", n.attrib["type"])]


def run(command, timeout, cwd=None):
    started = time.monotonic()
    result = subprocess.run(command, capture_output=True, timeout=timeout, cwd=cwd)
    return result.returncode, result.stdout + result.stderr, time.monotonic() - started


def compile_stage(work, stem, cg, profile, fast_math, optimization, psp2cgc, timeout):
    """Compiles `cg` into work/<stem>.gxp and .sdb, unless a finished compile is there (reruns reuse it; read_sdb then
    rejects one whose source or options differ). Returns the program."""
    gxp, sdb = work / (stem + ".gxp"), work / (stem + ".sdb")
    if not (gxp.exists() and sdb.exists()):
        # Bare file names, run in the work folder: psp2cgc derives the GXP's source GUID (bytes 16-19) from the source
        # file's name as given, so a full path would make the record depend on where the work folder is.
        command = [str(psp2cgc), *psp2cgc_arguments(profile, fast_math, cg.name, gxp.name, sdb.name, optimization)]
        code, output, seconds = run(command, timeout, cwd=work)
        (work / (stem + ".log")).write_bytes(output)
        (work / (stem + ".seconds")).write_text("%.3f\n" % seconds)
        if code or output.strip():
            for leftover in (gxp, sdb):
                leftover.unlink(missing_ok=True)
            raise ValueError("psp2cgc %s exit %d: %s" % (stem, code, output.decode(errors="replace")[:400]))
    return gxp.read_bytes()


def estimated_cycles(shaderperf, program_path):
    """psp2shaderperf's static estimate ("Total estimated cost: <n> cycles"), or None when it gives none in time."""
    if not shaderperf:
        return None
    try:
        code, output, _ = run([str(shaderperf), str(program_path), "-stats"], 120)
    except subprocess.TimeoutExpired:
        return None
    match = re.search(rb"Total estimated cost: ([0-9.]+) cycles", output)
    return float(match.group(1)) if code == 0 and match else None


def compile_pair(pair, work, translator, psp2cgc, timeout, fragment_optimization=1, shaderperf=None):
    """Translates and compiles one pair in `work`. Returns (binary, details, optimized fragment): the binary at the
    device's O1, and with fragment_optimization 3 the O3 fragment program when it binds exactly as the O1 one does
    (seedlib.interface_differences), else None. Raises ValueError when the pair cannot be prepared at all."""
    work.mkdir(parents=True, exist_ok=True)
    (work / "vertex.glsl").write_bytes(pair.vertex)
    (work / "fragment.glsl").write_bytes(pair.fragment)
    code, output, _ = run([str(translator), str(work / "vertex.glsl"), str(work / "fragment.glsl"),
                           str(work / "vertex.cg"), str(work / "fragment.cg")], 120)
    if code or output:
        raise ValueError("translator failed: %s" % output.decode(errors="replace").strip()[:400])
    stages, details = {}, {}
    for stage, profile, fast_math in (("vertex", "sce_vp_psp2", not pair.strict), ("fragment", "sce_fp_psp2", True)):
        cg = work / (stage + ".cg")
        program = compile_stage(work, stage, cg, profile, fast_math, 1, psp2cgc, timeout)
        source = pair.vertex if stage == "vertex" else pair.fragment
        sdb_matrices = read_sdb(work / (stage + ".sdb"), cg.read_bytes(), program, profile, fast_math)
        glsl_matrices = seedlib.glsl_matrix_uniforms(source)
        if sorted(sdb_matrices) != sorted(glsl_matrices):
            raise ValueError("%s matrix uniforms differ: SDB %s, GLSL %s" % (stage, sdb_matrices, glsl_matrices))
        stages[stage] = (seedlib.matrix_indices(program, glsl_matrices), program)
        seconds_file = work / (stage + ".seconds")
        details[stage] = {"gxp_bytes": len(program), "gxp_sha256": sha256(program),
                          "compile_seconds": float(seconds_file.read_text()) if seconds_file.exists() else None}
    binary = seedlib.assemble_binary(*seedlib.attribute_registers(stages["vertex"][1], pair.attributes),
                                     stages["vertex"], stages["fragment"])
    optimized = None
    if fragment_optimization != 1:
        # Codex's O3 fragment qualification (notes 2026-10-14-m16-offline-fragments.md): the same Cg and compiler,
        # options that differ only in the optimization level (read_sdb), no diagnostic, and a program that binds
        # exactly as the O1 one does. Anything else keeps the O1 program.
        stem = "fragment-O%d" % fragment_optimization
        cg = work / "fragment.cg"
        candidate = compile_stage(work, stem, cg, "sce_fp_psp2", True, fragment_optimization, psp2cgc, timeout)
        read_sdb(work / (stem + ".sdb"), cg.read_bytes(), candidate, "sce_fp_psp2", True, fragment_optimization)
        refused = seedlib.interface_differences(stages["fragment"][1], candidate)
        details[stem] = {"gxp_bytes": len(candidate), "gxp_sha256": sha256(candidate), "qualified": not refused,
                         "refused": refused}
        if shaderperf:
            details["fragment"]["estimated_cycles"] = estimated_cycles(shaderperf, work / "fragment.gxp")
            details[stem]["estimated_cycles"] = estimated_cycles(shaderperf, work / (stem + ".gxp"))
        if not refused:
            optimized = candidate
    return binary, details, optimized


def with_fragment(binary, fragment):
    """`binary` with its fragment program replaced; the prefix, the vertex stage and the (fragment) matrix list stay."""
    highest, registers, (vertex, (matrices, _)) = seedlib.split_binary(binary)
    return seedlib.assemble_binary(highest, registers, vertex, (matrices, fragment))


def prepare(args):
    out, work = outside_repository(args.out), outside_repository(args.work)
    # Absolute paths: Windows' CreateProcess does not resolve a relative program path with forward slashes.
    args.translator, args.psp2cgc = Path(args.translator).resolve(), Path(args.psp2cgc).resolve()
    for tool in (args.translator, args.psp2cgc):
        if not tool.is_file():
            sys.exit("shaderseed: %s does not exist" % tool)
    if args.fragment_optimization != 1 and not args.tag:
        # A record under the plain driver string must hold what the device's own O1 compile would; an optimized
        # program is announced by the namespace (spec M16-D15).
        sys.exit("shaderseed: --fragment-optimization %d needs a --tag naming it (the build's "
                 "JSRF_VITA_SHADER_CACHE_TAG), e.g. offlineFragment=qualifiedO3-runtimeO1" % args.fragment_optimization)
    args.shaderperf = Path(args.shaderperf).resolve() if args.shaderperf else None
    out.mkdir(parents=True, exist_ok=True)
    compiler = seedlib.compiler_identity()
    (out / SEED_MARKER).write_text("written by tools/shaderseed/shaderseed.py prepare; holds no device record\n")
    driver = seedlib.driver_string(args.archive_sha256, compiler, args.tag)
    identities = {}
    for path in walk([args.identities], (".identity",)):
        identity = path.read_bytes()
        identities[seedlib.cache_key(driver, identity)] = identity
    archives = set(args.reuse_archive) | {args.archive_sha256}
    runtime = Runtime(args.reuse_from, archives, compiler, {out, work}) if args.reuse_from else None
    entries, to_compile = {}, []
    for key, identity in sorted(identities.items()):
        pair = seedlib.parse_identity(identity)
        entry = {"key": key, "identity_sha256": sha256(identity), "identity_bytes": len(identity),
                 "strict_vertex": pair.strict, "attributes": [a.decode() for a in pair.attributes]}
        binary, why = runtime.binary_for(identity, pair) if runtime else (None, "no --reuse-from")
        if binary is not None:
            entry.update(source="device", device_archives=why, binary=binary)
        else:
            entry.update(source="pc", reuse_refused=why)
        if binary is None or args.compile_all or args.fragment_optimization != 1:
            to_compile.append((key, pair))
        entries[key] = entry

    def compile_one(item):
        key, pair = item
        try:
            # The work folder is named by the identity alone, so every namespace's run reuses the same compiles.
            folder = work / seedlib.identity_file_name(identities[key])[:16]
            return key, compile_pair(pair, folder, args.translator, args.psp2cgc, args.timeout,
                                     args.fragment_optimization, args.shaderperf), None
        except (ValueError, subprocess.TimeoutExpired, OSError) as error:
            return key, None, str(error)

    with ThreadPoolExecutor(max_workers=args.jobs) as pool:
        for key, result, error in pool.map(compile_one, to_compile):
            entry = entries[key]
            if error:
                entry["pc_error"] = error
                print("prepare: %s failed: %s" % (key, error), file=sys.stderr)
                continue
            binary, details, optimized = result
            entry["pc"] = details
            entry["pc_binary_sha256"] = sha256(binary)
            if entry["source"] == "pc":
                entry["binary"] = binary
            else:
                # The device's binary and the PC's should be the same program apart from the compiler's header stamps.
                entry["pc_matches_device"] = compare_binaries(entry["binary"], binary)
            if optimized is None:
                continue
            same = entry.get("pc_matches_device")
            if same and not (same["prefix"] and same["fragment"]["matrices"] and same["fragment"]["gxp_without_stamps"]):
                # The O3 program is qualified against the PC's O1 one; it replaces the device's only when that is the
                # device's own program apart from the compiler's stamps (the same Cg and options).
                entry["fragment_optimization_refused"] = "the device's fragment program is not the PC's O1 one"
                continue
            entry["binary"] = with_fragment(entry["binary"], optimized)
            entry["source"] += "+fragment-O%d" % args.fragment_optimization
    manifest = {"driver": driver.decode(), "records": []}
    for key, entry in sorted(entries.items()):
        binary = entry.pop("binary", None)
        if binary is not None:
            record = seedlib.encode_record(driver, identities[key], binary)
            (out / (key + ".bin")).write_bytes(record)
            entry["record_sha256"] = sha256(record)
            entry["record_bytes"] = len(record)
        manifest["records"].append(entry)
    (out.parent / (out.name + ".manifest.json")).write_text(json.dumps(manifest, indent=1) + "\n")
    counts = {}
    for entry in manifest["records"]:
        state = entry["source"] if "record_sha256" in entry else "missing"
        counts[state] = counts.get(state, 0) + 1
    print("prepare: %d identities -> %s (%s); manifest %s" % (
        len(entries), out, ", ".join("%s %d" % item for item in sorted(counts.items())),
        out.parent / (out.name + ".manifest.json")))
    return 0 if "missing" not in counts else 1


def compare_binaries(left, right):
    """How two serialized programs differ: the attribute prefix, and each stage's matrix list and GXP, the GXP both
    exactly and without the compiler's header stamps (seedlib.COMPILER_STAMP_BYTES)."""
    a, b = seedlib.split_binary(left), seedlib.split_binary(right)
    out = {"identical": left == right, "prefix": a[:2] == b[:2]}
    for index, stage in enumerate(("vertex", "fragment")):
        (a_matrices, a_gxp), (b_matrices, b_gxp) = a[2][index], b[2][index]
        out[stage] = {"matrices": a_matrices == b_matrices, "gxp": a_gxp == b_gxp,
                      "gxp_without_stamps": seedlib.without_compiler_stamp(a_gxp) == seedlib.without_compiler_stamp(b_gxp)}
    return out


def compare(args):
    """Checks records fetched from the device (scripts/vita_shader_seed.ps1 -Fetch) against the seed's."""
    differences = 0
    for fetched in sorted(Path(args.fetched).glob("*.bin")):
        seeded = Path(args.seed) / fetched.name
        if not seeded.exists():
            print("compare: %s: not in the seed" % fetched.name)
            differences += 1
            continue
        device_record, seed_record = fetched.read_bytes(), seeded.read_bytes()
        if device_record == seed_record:
            print("compare: %s: byte-identical" % fetched.name)
            continue
        differences += 1
        device, seed = seedlib.decode_record(device_record), seedlib.decode_record(seed_record)
        print("compare: %s: differs (driver %s, identity %s): %s" % (
            fetched.name, "same" if device[0] == seed[0] else "DIFFERENT",
            "same" if device[1] == seed[1] else "DIFFERENT", json.dumps(compare_binaries(device[2], seed[2]))))
    return 1 if differences else 0


def check(args):
    driver = seedlib.driver_string(args.archive_sha256, seedlib.compiler_identity(), args.tag)
    failures = records = 0
    for path in sorted(Path(args.seed).glob("*.bin")):
        records += 1
        try:
            record_driver, identity, binary = seedlib.decode_record(path.read_bytes())
            if record_driver != driver:
                raise ValueError("driver differs: %s" % record_driver.decode(errors="replace"))
            if seedlib.cache_key(driver, identity) != path.stem:
                raise ValueError("file name is not the key of its driver and identity")
            pair = seedlib.parse_identity(identity)
            highest, registers, (vertex, fragment) = seedlib.split_binary(binary)
            for indices, gxp in (vertex, fragment):
                parameters = seedlib.gxp_parameters(gxp)
                if any(i >= len(parameters) for i in indices):
                    raise ValueError("matrix index out of range")
            if (highest, registers) != seedlib.attribute_registers(vertex[1], pair.attributes):
                raise ValueError("attribute prefix is not vitaGL's for these bindings")
        except ValueError as error:
            failures += 1
            print("check: %s: %s" % (path.name, error), file=sys.stderr)
    print("check: %d records, %d failed" % (records, failures))
    return 1 if failures or not records else 0


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    sub = parser.add_subparsers(dest="command", required=True)
    p = sub.add_parser("collect", help="gather identities into one folder")
    p.add_argument("--out", required=True)
    p.add_argument("sources", nargs="+", help="folders of identities, records or plans")
    p = sub.add_parser("prepare", help="write one record per identity")
    p.add_argument("--identities", required=True)
    p.add_argument("--archive-sha256", required=True, help="the vitaGL archive the target build links")
    p.add_argument("--tag", default="", help="the target build's JSRF_VITA_SHADER_CACHE_TAG")
    p.add_argument("--out", required=True, help="the seed folder: <key>.bin records")
    p.add_argument("--work", required=True, help="translation and compiler outputs, kept for reruns")
    p.add_argument("--translator", required=True, help="build_translator.py's translate executable")
    p.add_argument("--psp2cgc", required=True, help="the PSP2 SDK's psp2cgc.exe")
    p.add_argument("--reuse-from", nargs="*", default=[], help="folders of records the device compiled")
    p.add_argument("--reuse-archive", action="append", default=[],
                   help="a vitaGL archive SHA-256 whose device records may be re-keyed (same revision and settings)")
    p.add_argument("--compile-all", action="store_true", help="also compile reused pairs, to compare")
    p.add_argument("--fragment-optimization", type=int, choices=(1, 3), default=1,
                   help="3: use each pair's O3 fragment program where it binds exactly as the O1 one (needs --tag)")
    p.add_argument("--shaderperf", help="psp2shaderperf.exe: record static cycle estimates of O1 and optimized fragments")
    p.add_argument("--jobs", type=int, default=max(1, (os.cpu_count() or 2) - 1))
    p.add_argument("--timeout", type=int, default=1800, help="seconds per psp2cgc run")
    p = sub.add_parser("compare", help="compare records fetched from the device with the seed's")
    p.add_argument("--seed", required=True)
    p.add_argument("--fetched", required=True)
    p = sub.add_parser("check", help="check a seed folder against the target driver")
    p.add_argument("--seed", required=True)
    p.add_argument("--archive-sha256", required=True)
    p.add_argument("--tag", default="")
    args = parser.parse_args()
    return {"collect": collect, "prepare": prepare, "compare": compare, "check": check}[args.command](args) or 0


if __name__ == "__main__":
    sys.exit(main())
