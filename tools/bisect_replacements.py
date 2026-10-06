#!/usr/bin/env python3
"""Finds the game-function replacement that makes a deterministic run diverge (spec M7 section 1 criterion 4, M7-D7).

usage: bisect_replacements.py --reference <pristine.hashes> --suspects <list> [--snapshot <warm userdata folder>]
                              -- <jsrf.exe> <arguments...>

<pristine.hashes> is the hash log of a run with `--replacements none`, made by the same jsrf.exe build from the same
warm Z: cache (spec M4b section 4.3). <list> names the suspects, one replacement per line; blank lines and lines
starting with '#' are skipped. The arguments after `--` are the jsrf.exe command of that run without --replacements,
--hash-log and --hash-compare (--deterministic, --input-script, --run-for, ...).

Each step runs the command with `--replacements <file> --hash-compare <pristine.hashes>`, where the file turns every
replacement off (`-*`) and then turns on one half of the remaining suspects. With --snapshot, every run starts from its
own copy of that userdata folder (`--userdata <copy>`), as the lockstep tests do. jsrf.exe exits with 3 at the first
frame whose hash differs and with 0 when none does; any other exit code stops the bisection.

The first run enables every suspect: it must diverge. Then each run halves the suspects: a half that diverges holds the
culprit, and when it does not, the other half does. The last suspect left must have diverged alone: unless its own run
already showed that, it is run alone once more, so a divergence that needs two replacements together is reported, not
blamed on one of them. That is at most log2(n) + 2 runs.

Prints one line per run and then `culprit: <name>` (exit 0). Prints `no divergence` when all the suspects together
match the reference, or `no single culprit among: <names>` (exit 1). Exits 2 on a usage error or a run that ends with
another exit code.
"""
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path

DIVERGED = 3   # jsrf.exe's exit code for a hash difference (spec M4b section 4.3)
MATCHED = 0


class RunFailed(Exception):
    pass


def read_suspects(text):
    names = []
    for line in text.splitlines():
        line = line.strip()
        if line and not line.startswith("#"):
            names.append(line)
    return names


def replacements_text(enabled):
    """A --replacements file (spec M7-D6) that turns on exactly `enabled`."""
    return "".join(["-*\n"] + [name + "\n" for name in enabled])


def print_now(line):
    print(line, flush=True)   # before the next run's own output


def bisect(suspects, diverges, report=print_now):
    """The culprit's name, or None. `diverges(names)` runs the game with exactly `names` replaced and says whether its
    hashes differ from the reference."""
    def run(names):
        result = diverges(names)
        report(f"{len(names)} of {len(suspects)}: {', '.join(names)}: {'diverged' if result else 'matched'}")
        return result

    if not run(suspects):
        report("no divergence")
        return None
    remaining = list(suspects)
    alone_diverged = len(suspects) == 1   # whether `remaining` has been run by itself and diverged
    while len(remaining) > 1:
        half = remaining[:len(remaining) // 2]
        if run(half):
            remaining = half
            alone_diverged = len(half) == 1
        else:
            remaining = remaining[len(half):]
            alone_diverged = False
    if not alone_diverged and not run(remaining):
        report("no single culprit among: " + ", ".join(suspects))
        return None
    report(f"culprit: {remaining[0]}")
    return remaining[0]


def game_runner(command, reference, snapshot, work):
    """diverges(names) for bisect: one jsrf.exe run per call, with its own replacements file and userdata copy."""
    count = [0]

    def diverges(names):
        count[0] += 1
        listing = work / f"replacements_{count[0]}.txt"
        listing.write_text(replacements_text(names), encoding="utf-8")
        arguments = list(command) + ["--replacements", str(listing), "--hash-compare", str(reference)]
        if snapshot:
            userdata = work / f"userdata_{count[0]}"
            shutil.copytree(snapshot, userdata)
            arguments += ["--userdata", str(userdata)]
        code = subprocess.run(arguments).returncode
        if snapshot:
            shutil.rmtree(userdata, ignore_errors=True)
        if code not in (MATCHED, DIVERGED):
            raise RunFailed(f"run {count[0]} ({', '.join(names)}) exited with {code}")
        return code == DIVERGED

    return diverges


def parse_arguments(argv):
    """(reference, suspects file, snapshot or None, command) or raises ValueError."""
    if "--" not in argv:
        raise ValueError("missing -- before the jsrf.exe command")
    split = argv.index("--")
    options, command = argv[1:split], argv[split + 1:]
    values = {"--reference": None, "--suspects": None, "--snapshot": None}
    i = 0
    while i < len(options):
        if options[i] not in values or i + 1 >= len(options):
            raise ValueError(f"unexpected argument {options[i]}")
        values[options[i]] = options[i + 1]
        i += 2
    if not values["--reference"] or not values["--suspects"] or not command:
        raise ValueError("--reference, --suspects and the jsrf.exe command are required")
    return Path(values["--reference"]), Path(values["--suspects"]), values["--snapshot"], command


def main(argv, runner=game_runner):
    try:
        reference, suspects_file, snapshot, command = parse_arguments(argv)
        suspects = read_suspects(suspects_file.read_text(encoding="utf-8"))
        if not suspects:
            raise ValueError(f"{suspects_file} names no replacement")
        if not reference.is_file():
            raise ValueError(f"{reference} does not exist")
    except (OSError, ValueError) as e:
        print(f"bisect_replacements: {e}", file=sys.stderr)
        print(__doc__.split("\n\n")[1], file=sys.stderr)
        return 2
    with tempfile.TemporaryDirectory(prefix="jsrf_bisect_") as work:
        try:
            culprit = bisect(suspects, runner(command, reference, snapshot, Path(work)))
        except (OSError, RunFailed) as e:
            print(f"bisect_replacements: {e}", file=sys.stderr)
            return 2
    sys.stdout.flush()
    return 0 if culprit else 1


if __name__ == "__main__":
    sys.exit(main(sys.argv))
