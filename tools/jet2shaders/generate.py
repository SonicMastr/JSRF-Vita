#!/usr/bin/env python3
"""Writes the HLSL of Jet2's shaders from the user's clone, into a folder outside the repository (run in WSL or on
Linux: it builds gen/jet2gen with g++ against the clone's shaders.cpp).

    python3 tools/jet2shaders/generate.py --jet2 <clone> --out <folder> [--keys <key file> ...] [--no-sample]

<folder>/keys/    vp.keys (the game's vertex programs), sample.keys, pixeldefs.txt
<folder>/hlsl/    <stage>_<FNV-1a 64 of the text>.hlsl for every key and host shader; index.txt: file stage mask
<folder>/work/gen the generator's build

--keys takes the keys a running PC build of Jet2 collected (format: gen/jet2gen.cpp).
"""
import argparse
import re
import subprocess
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))

import extract  # noqa: E402
import psp2_tools  # noqa: E402

HLSL_NAME = re.compile(r'^(?:vp|ff|ps|host)_[0-9a-f]{16}\.hlsl$')


def key_line(stage, mask, words):
    return ' '.join(['%s %04x' % (stage, mask)] + ['%08x' % word for word in words])


def write_game_keys(game, folder):
    psp2_tools.write_text(folder / 'vp.keys', '# the game\'s NV2A vertex programs\n' + ''.join(
        key_line('vp', mask, words) + '\n' for mask, words, _ in game.programs))
    psp2_tools.write_text(folder / 'pixeldefs.txt', ''.join(
        ' '.join('%08x' % word for word in definition) + '\n' for definition in game.pixel_definitions))


def clear_old_sources(folder):
    """Only the files this tool writes, one at a time."""
    for path in folder.glob('*.hlsl'):
        if HLSL_NAME.match(path.name):
            path.unlink()


def run(command, **options):
    result = subprocess.run([str(part) for part in command], capture_output=True, text=True, **options)
    if result.returncode != 0:
        raise SystemExit('%s failed (exit %d):\n%s%s' % (command[0], result.returncode, result.stdout, result.stderr))
    return result.stdout


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('--jet2', required=True, type=Path, help='the user\'s clone of Jet2 (read only)')
    parser.add_argument('--out', required=True, type=Path, help='a folder outside the repository')
    parser.add_argument('--keys', nargs='*', type=Path, default=[], help='collected key files')
    parser.add_argument('--no-sample', action='store_true', help='only the game\'s programs and --keys')
    options = parser.parse_args()
    out = options.out.resolve()
    psp2_tools.require_outside_repository(out, 'output folder')

    keys, hlsl, build = out / 'keys', out / 'hlsl', out / 'work' / 'gen'
    for folder in (keys, hlsl, build):
        folder.mkdir(parents=True, exist_ok=True)

    game = extract.Game(options.jet2)
    write_game_keys(game, keys)
    run(['bash', HERE / 'gen' / 'build.sh', options.jet2.resolve(), build])
    key_files = [keys / 'vp.keys']
    if not options.no_sample:
        psp2_tools.write_text(keys / 'sample.keys', run([build / 'jet2gen', 'sample', keys / 'pixeldefs.txt']))
        key_files.append(keys / 'sample.keys')
    key_files += options.keys

    clear_old_sources(hlsl)
    listed = run([build / 'jet2gen', 'hlsl', hlsl] + key_files).splitlines()
    for name, text in extract.host_shaders(options.jet2):
        data = text.encode('utf-8')
        file_name = 'host_%016x.hlsl' % psp2_tools.fnv1a64(data)
        (hlsl / file_name).write_bytes(data)
        listed.append('%s host:%s 0000' % (file_name, name))
    psp2_tools.write_text(hlsl / 'index.txt', ''.join(line + '\n' for line in sorted(listed)))

    print('game: %d program arrays, %d used by %d CreateVertexShader calls; %d distinct (program, mask); '
          '%d pixel definitions' % (len(game.program_arrays), len(game.used_arrays), game.call_count,
                                    len(game.programs), len(game.pixel_definitions)))
    counts = {}
    for line in listed:
        family = line.split()[1].split(':')[0]
        counts[family] = counts.get(family, 0) + 1
    print('sources: %s (%d in all)' % (', '.join('%s %d' % item for item in sorted(counts.items())), len(listed)))


if __name__ == '__main__':
    main()
