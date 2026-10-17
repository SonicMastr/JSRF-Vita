"""Configures the repository for the PS Vita and checks the compile flags CMake wrote into build.ninja (spec M16):

  - every object of game_recomp (the translation) is compiled with -Os, after the Release type's -O3, so -Os wins;
  - the decompiled game code (`game`) keeps -O3: -Os is the translation's alone;
  - rhi is compiled with JSRF_GLES2_STATE_CACHE=1 and JSRF_GLES2_FAST_VERTEX_LOWERING=1, the Vita's defaults, since the
    configure sets neither.

The translation is the committed fixture translation (tests/recomp/generated), so no game code is needed. Every check
runs and each failure is printed; the exit status is 1 when any failed. Run by this folder's CMakeLists.txt.
"""
import argparse
import os
import re
import subprocess
import sys
from pathlib import Path


def configure(args):
    """A fresh configure of the repository with the Vita toolchain; returns build.ninja's text."""
    env = dict(os.environ, VITASDK=args.vitasdk)
    command = [args.cmake, "--fresh", "-S", args.repo, "-B", args.tree, "-G", "Ninja",
               f"-DCMAKE_MAKE_PROGRAM={args.ninja}", "-DCMAKE_BUILD_TYPE=Release",
               "--toolchain", str(Path(args.repo) / "cmake" / "toolchains" / "vita.cmake"),
               f"-DJSRF_RECOMP_DIR={Path(args.repo) / 'tests' / 'recomp' / 'generated'}"]
    result = subprocess.run(command, env=env, capture_output=True, text=True)
    if result.returncode != 0:
        print(result.stdout + result.stderr)
        sys.exit(f"vita_recomp_flags: configuring the repository for the Vita failed ({' '.join(command)})")
    return (Path(args.tree) / "build.ninja").read_text(encoding="utf-8")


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


def main():
    parser = argparse.ArgumentParser()
    for name in ("--cmake", "--ninja", "--repo", "--vitasdk", "--tree"):
        parser.add_argument(name, required=True)
    args = parser.parse_args()

    statements = compile_statements(configure(args))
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
    for define in ("JSRF_GLES2_STATE_CACHE=1", "JSRF_GLES2_FAST_VERTEX_LOWERING=1"):
        for path, variables in sorted(rhi.items()):
            if "-D" + define not in variables.get("DEFINES", "").split():
                failures.append(f"{path}: rhi is not compiled with {define}, the Vita's default")
                break   # one object says it for the library

    for failure in failures:
        print(f"vita_recomp_flags: {failure}")
    if failures:
        return 1
    print(f"vita_recomp_flags: {len(translation)} translation objects at -O3 then -Os, {len(game)} game objects at "
          f"-O3, rhi with the state cache and the bounded vertex lowering on")
    return 0


if __name__ == "__main__":
    sys.exit(main())
