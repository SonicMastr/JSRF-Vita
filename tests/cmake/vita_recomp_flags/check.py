"""Configures the repository for the PS Vita and checks the compile flags CMake wrote into build.ninja (spec M16):

  - every object of game_recomp (the translation) is compiled with -Os, after the Release type's -O3, so -Os wins;
  - the decompiled game code (`game`) keeps -O3: -Os is the translation's alone;
  - rhi is compiled with JSRF_GLES2_STATE_CACHE=1, the Vita's default, since the configure does not set it;
  - jsrf-native links with a 64 KiB max page size, so the data segment leaves room for vita-elf-create's SCE data after
    the text segment;
  - rhi is compiled with JSRF_FAST_VERTEX_LOWERING=1 by default on the Vita (spec M16-D3a: qualified on the devkit, no
    heavy-scene loss and no heap failure), =0 with -DJSRF_FAST_VERTEX_LOWERING=OFF, and =1 with the deprecated alias
    -DJSRF_GLES2_FAST_VERTEX_LOWERING=ON (which also makes CMake warn that the name is deprecated). The option is
    renderer-neutral (spec M17): the GLES2 and gxm code read only the new define;
  - the default shader cache folder follows the lowering, because the bounded programs are extra program pairs that a
    folder seeded without them would compile cold on the device: ux0:data/jsrf/shaders-fvl with it, ux0:data/jsrf/shaders
    without it; an explicit -DJSRF_VITA_SHADER_CACHE_DIR always wins;

The translation is the committed fixture translation (tests/recomp/generated), so no game code is needed. Every check
runs and each failure is printed; the exit status is 1 when any failed. Run by this folder's CMakeLists.txt.
"""
import argparse
import os
import re
import subprocess
import sys
from pathlib import Path


def configure(args, extra=()):
    """A fresh configure of the repository with the Vita toolchain; `extra` are further -D options. Returns
    (build.ninja's text, CMake's output)."""
    env = dict(os.environ, VITASDK=args.vitasdk)
    command = [args.cmake, "--fresh", "-S", args.repo, "-B", args.tree, "-G", "Ninja",
               f"-DCMAKE_MAKE_PROGRAM={args.ninja}", "-DCMAKE_BUILD_TYPE=Release",
               "--toolchain", str(Path(args.repo) / "cmake" / "toolchains" / "vita.cmake"),
               f"-DJSRF_RECOMP_DIR={Path(args.repo) / 'tests' / 'recomp' / 'generated'}", *extra]
    result = subprocess.run(command, env=env, capture_output=True, text=True)
    if result.returncode != 0:
        print(result.stdout + result.stderr)
        sys.exit(f"vita_recomp_flags: configuring the repository for the Vita failed ({' '.join(command)})")
    return (Path(args.tree) / "build.ninja").read_text(encoding="utf-8"), result.stdout + result.stderr


def compile_statements(ninja):
    """{object path: {variable: value}} for every C++ compile statement. CMake writes each as a `build` line whose
    rule starts with CXX_COMPILER__, followed by its variables, indented, one per line."""
    out = {}
    current = None
    for line in ninja.splitlines():
        if line.startswith("build "):
            output, _, rest = line[len("build "):].partition(": ")
            current = {} if rest.startswith("CXX_COMPILER__") else None
            if current is not None:
                out[output.replace("$ ", " ").replace("$:", ":")] = current
        elif current is not None and line.startswith("  ") and " = " in line:
            name, _, value = line.strip().partition(" = ")
            current[name] = value
        elif not line.startswith("  "):
            current = None
    return out


def of_target(statements, target):
    marker = f"/CMakeFiles/{target}.dir/"
    return {path: variables for path, variables in statements.items() if marker in "/" + path}


def optimisation_flags(flags):
    """The -O options of a FLAGS line, in order: GCC takes the last one."""
    return [f for f in flags.split() if re.fullmatch(r"-O[0-9sgz]?|-Ofast", f)]


def fast_vertex_define(statements):
    """The value rhi is compiled with for JSRF_FAST_VERTEX_LOWERING ("1", "0") or None; also fails on the old name,
    which no object may define any more."""
    values = set()
    for variables in of_target(statements, "rhi").values():
        for define in variables.get("DEFINES", "").split():
            if define.startswith("-DJSRF_FAST_VERTEX_LOWERING="):
                values.add(define.split("=", 1)[1])
            elif define.startswith("-DJSRF_GLES2_FAST_VERTEX_LOWERING"):
                values.add("old:" + define)
    return values


def cache_directories(statements):
    """The JSRF_VITA_SHADER_CACHE_DIR values rhi is compiled with. CMake writes the string literal's quotes escaped
    (a backslash before each quote), so the path is cut out between the quotes."""
    values = set()
    for variables in of_target(statements, "rhi").values():
        for found in re.findall(r'-DJSRF_VITA_SHADER_CACHE_DIR=\\*"([^"\\]*)', variables.get("DEFINES", "")):
            values.add(found)
    return values


def link_flags(ninja, target):
    """The LINK_FLAGS of `target`'s link statement (a `build` line whose rule starts with CXX_EXECUTABLE_LINKER__<target>),
    or None when there is none."""
    current = False
    for line in ninja.splitlines():
        if line.startswith("build "):
            current = f": CXX_EXECUTABLE_LINKER__{target}_" in line
        elif current and line.strip().startswith("LINK_FLAGS = "):
            return line.strip()[len("LINK_FLAGS = "):]
        elif not line.startswith("  "):
            current = False
    return None


def check_fast_vertex_lowering(args, default_rhi, default_statements):
    """The option's new name, its deprecated alias, the Vita default and the cache folder that follows it."""
    failures = []
    default = set()
    for variables in default_rhi.values():
        for define in variables.get("DEFINES", "").split():
            if define.startswith("-DJSRF_FAST_VERTEX_LOWERING=") or define.startswith("-DJSRF_GLES2_FAST_VERTEX_LOWERING"):
                default.add(define)
    if default != {"-DJSRF_FAST_VERTEX_LOWERING=1"}:
        failures.append(f"by default rhi is compiled with {sorted(default)}; expected only -DJSRF_FAST_VERTEX_LOWERING=1 "
                        "(the Vita builds the bounded vertex lowering unless told not to)")
    folder = cache_directories(default_statements)
    if folder != {"ux0:data/jsrf/shaders-fvl"}:
        failures.append(f"by default the shader cache folder is {sorted(folder)}; expected ux0:data/jsrf/shaders-fvl "
                        "with the lowering on")

    ninja, output = configure(args, ["-DJSRF_FAST_VERTEX_LOWERING=OFF"])
    statements = compile_statements(ninja)
    off = fast_vertex_define(statements)
    if off != {"0"}:
        failures.append(f"-DJSRF_FAST_VERTEX_LOWERING=OFF compiles rhi with {sorted(off)}; expected only "
                        "-DJSRF_FAST_VERTEX_LOWERING=0")
    folder = cache_directories(statements)
    if folder != {"ux0:data/jsrf/shaders"}:
        failures.append(f"with the lowering off the shader cache folder is {sorted(folder)}; expected "
                        "ux0:data/jsrf/shaders")

    ninja, output = configure(args, ["-DJSRF_FAST_VERTEX_LOWERING=ON", "-DJSRF_VITA_SHADER_CACHE_DIR=ux0:data/jsrf/mine"])
    folder = cache_directories(compile_statements(ninja))
    if folder != {"ux0:data/jsrf/mine"}:
        failures.append(f"an explicit -DJSRF_VITA_SHADER_CACHE_DIR gives {sorted(folder)}; expected ux0:data/jsrf/mine")

    ninja, output = configure(args, ["-DJSRF_FAST_VERTEX_LOWERING=ON"])
    on = fast_vertex_define(compile_statements(ninja))
    if on != {"1"}:
        failures.append(f"-DJSRF_FAST_VERTEX_LOWERING=ON compiles rhi with {sorted(on)}; expected only "
                        "-DJSRF_FAST_VERTEX_LOWERING=1")
    if "deprecated" in output.lower():
        failures.append("-DJSRF_FAST_VERTEX_LOWERING=ON must not warn about a deprecated option")

    ninja, output = configure(args, ["-DJSRF_GLES2_FAST_VERTEX_LOWERING=ON"])
    alias = fast_vertex_define(compile_statements(ninja))
    if alias != {"1"}:
        failures.append(f"the deprecated -DJSRF_GLES2_FAST_VERTEX_LOWERING=ON compiles rhi with {sorted(alias)}; "
                        "expected only -DJSRF_FAST_VERTEX_LOWERING=1 (the alias sets the new option)")
    if "JSRF_GLES2_FAST_VERTEX_LOWERING is deprecated" not in output:
        failures.append("the deprecated alias must make CMake warn 'JSRF_GLES2_FAST_VERTEX_LOWERING is deprecated'")
    return failures


def main():
    parser = argparse.ArgumentParser()
    for name in ("--cmake", "--ninja", "--repo", "--vitasdk", "--tree"):
        parser.add_argument(name, required=True)
    args = parser.parse_args()

    ninja, _ = configure(args)
    statements = compile_statements(ninja)
    failures = []

    translation = of_target(statements, "game_recomp")
    sources = sorted(p.name for p in (Path(args.repo) / "tests" / "recomp" / "generated").glob("recomp_*.cpp"))
    if len(translation) != len(sources):
        failures.append(f"game_recomp has {len(translation)} compiled objects; the translation has {len(sources)} "
                        f"sources ({', '.join(sources)})")
    for path, variables in sorted(translation.items()):
        levels = optimisation_flags(variables.get("FLAGS", ""))
        if "-O3" not in levels or levels[-1] != "-Os":
            failures.append(f"{path}: the translation's -O options are {levels}; expected -O3, then -Os last")

    game = of_target(statements, "game")
    if not game:
        failures.append("no object of the game library in build.ninja")
    for path, variables in sorted(game.items()):
        levels = optimisation_flags(variables.get("FLAGS", ""))
        if not levels or levels[-1] != "-O3":
            failures.append(f"{path}: the game library's -O options are {levels}; expected -O3 last (-Os is only "
                            "the translation's)")

    rhi = of_target(statements, "rhi")
    if not rhi:
        failures.append("no object of the rhi library in build.ninja")
    for path, variables in sorted(rhi.items()):
        if "-DJSRF_GLES2_STATE_CACHE=1" not in variables.get("DEFINES", "").split():
            failures.append(f"{path}: rhi is not compiled with JSRF_GLES2_STATE_CACHE=1, the Vita's default")
            break   # one object says it for the library

    # vita-elf-create puts the module's SCE data (about 5 KiB) after the text segment, so jsrf-native links with a 64 KiB
    # max page size, which starts the data segment at least 64 KiB after the text (host_native/CMakeLists.txt).
    flags = link_flags(ninja, "jsrf-native")
    if flags is None:
        failures.append("no link statement for jsrf-native in build.ninja")
    elif "-Wl,-z,max-page-size=0x10000" not in flags.split():
        failures.append(f"jsrf-native links with {flags!r}; expected -Wl,-z,max-page-size=0x10000 (room for "
                        "vita-elf-create's SCE data after the text segment)")

    failures += check_fast_vertex_lowering(args, rhi, statements)

    for failure in failures:
        print(f"vita_recomp_flags: {failure}")
    if failures:
        return 1
    print(f"vita_recomp_flags: {len(translation)} translation objects at -O3 then -Os, {len(game)} game objects at "
          f"-O3, rhi with the state cache on, fast vertex lowering default on (cache folder follows it) / off / deprecated alias")
    return 0


if __name__ == "__main__":
    sys.exit(main())
