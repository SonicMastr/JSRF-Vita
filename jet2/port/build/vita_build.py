#!/usr/bin/env python3
"""Builds Jet2 (the game and Jet2's host layer) for the PS Vita and tries the link. Run through
scripts/jet2_port_build.sh, which lists the environment variables."""
import argparse

import calls_step
import compiler
import config
import flags
import jet2_scripts
import link
import report
import shadow
import thinlto
import virtual_alias
import xdk


def main():
    parser = argparse.ArgumentParser(description='Builds Jet2 for the PS Vita (see scripts/jet2_port_build.sh).')
    parser.add_argument('--no-link', action='store_true', help='compile only')
    args = parser.parse_args()

    paths = config.Paths()
    build = jet2_scripts.load_jet2_build(paths)
    skipped = shadow.prepare(build, paths)
    shadow.prepare_host(paths)
    virtual_alias.write(build, paths)
    xdk.prepare(paths)
    calls_step.prepare(paths)   # the device thread's renames, names and trampolines (jet2/port/calls)
    print(f'layout checks of the game active in the shadow tree: {shadow.layout_checks(paths)}')
    for name, why in skipped:
        print(f'skipped (Jet2 changed the text): {name}: {why}')

    game_objects, game_failed = compiler.compile_all(build, paths, 'game')
    host_objects, failed = [], {'game': game_failed}
    for kind in ('host', 'platform', 'port'):   # linked before the game's: the first definition of a name wins
        objects, failed[kind] = compiler.compile_all(build, paths, kind)
        host_objects += objects
    host_objects.append(calls_step.trampolines(paths))   # the real names of the entries that wait
    report.compile_failures(paths, failed)
    if args.no_link:
        return
    if config.GAME_LTO:
        game_objects = thinlto.native(paths, game_objects, host_objects, flags.game(paths))
    calls_step.check(paths, game_objects + host_objects)   # no entry of the device layer is missed or not renamed
    status = link.attempt(build, paths, game_objects, host_objects)
    raise SystemExit(status)


if __name__ == '__main__':
    main()
