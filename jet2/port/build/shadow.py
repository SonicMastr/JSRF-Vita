"""The shadow tree: Jet2Decomp's source with Jet2's src/ over it, patched for this target (see edits.py).

Jet2's own sync_shadow() does the copy, the overlay and the clean-up; its per-file rewrite is replaced here."""
import hashlib
import re
import shutil

import config
import edits as choice
import patch_source

GAME_FOLDERS = ('JSRF/', 'MUSASHI/', 'CRI/')


def x64_scope(paths, name):
    scope = {}
    path = paths.jet2 / 'x64' / name
    exec(compile(path.read_text(encoding='utf-8'), str(path), 'exec'), scope)
    return scope


def selected_edits(build, paths):
    """(edits for Jet2's files, fixes for any file): build.x64_edits() without the LP64-only entries."""
    wanted, fixes = build.x64_edits()
    for rel, text, _ in choice.LP64_ONLY:
        before = len(fixes.get(rel, ()))
        fixes[rel] = [pair for pair in fixes.get(rel, ()) if pair[0] != text]
        if len(fixes[rel]) != before - 1:
            raise SystemExit(f'shadow: the LP64-only entry of {rel} is not in Jet2 any more: {text}')
    return wanted, fixes


def kept_rewrites(build):
    kept = [(pattern, to) for pattern, to in build.X64_REWRITES if pattern.pattern != choice.LAYOUT_CHECK_REWRITE]
    if len(kept) != len(build.X64_REWRITES) - 1:
        raise SystemExit('shadow: build.py no longer has the layout check rewrite that is left out here')
    return kept


def apply_pairs(rel, text, pairs):
    text = text.replace('\r\n', '\n')
    for old, new in pairs:
        count = text.count(old)
        if count != 1:
            raise SystemExit(f'shadow: {rel} has {count} of {old!r}, not one')
        text = text.replace(old, new)
    return text


def make_rewrite(build):
    rewrites = kept_rewrites(build)

    def rewrite(rel, text, edits, fixes={}):
        text = apply_pairs(rel, text, [*edits.get(rel, ()), *fixes.get(rel, ())])
        if rel.startswith(GAME_FOLDERS) and not rel.endswith('.c'):
            text = build.enum_int(text)
        if rel in build.X64_LITERAL_TABLES:
            text = build.literal_elements(text)
        for pattern, replacement in rewrites:
            text = pattern.sub(replacement, text)
        return text

    return rewrite


def apply_patch_source(source):
    """The single-instruction edits and the engine's assembly units (patch_source.py). Returns the
    edits skipped because Jet2 already changed the text."""
    skipped = []
    for name, old, new, count, why in patch_source.EDITS:
        path = source / name
        if old not in path.read_text(encoding='latin-1'):
            skipped.append((name, why))
            continue
        patch_source.replace(path, old, new, count, why)
    for name, expected in patch_source.ASSEMBLY_UNITS.items():
        patch_source.declare_assembly_functions(source / name, expected)
    for name, old, new, count, why in choice.PORT_EDITS:
        patch_source.replace(source / name, old, new, count, why)
    for rewrite, sites, why in choice.GAME_REWRITES:
        for name, expected in sites.items():
            path = source / name
            text, count = rewrite(path.read_text(encoding='latin-1'))
            if count != expected:
                raise SystemExit(f'shadow: {name}: {count} rewrites, expected {expected} ({why})')
            path.write_text(text, encoding='latin-1', newline='\n')
    # libstdc++'s std::vector is 12 bytes, the 2002 library's 16: checks behind a vector member cannot hold.
    for name, checks in patch_source.STALE_CHECKS:
        path = source / name
        for check in checks:
            if f'typedef char {check}[' in path.read_text(encoding='latin-1'):
                patch_source.replace(path, f'typedef char {check}[', f'// (not on this C++ library) typedef char {check}[', 1,
                                     'a layout check after a std::vector member')
            else:
                skipped.append((name, check))
    return skipped


def copy_engine(source):
    engine = source / 'ENGINE'
    engine.mkdir(exist_ok=True)
    for path in sorted((config.PORT / 'engine').glob('*')):
        shutil.copyfile(path, engine / path.name)


def inputs_digest(paths):
    """Everything the copies are made from: Jet2's files, the XDK's headers, and this port's lists of changes, which
    are Python (their includes of the port's headers are by name) and the engine's files."""
    digest = hashlib.sha256()
    clone = [paths.jet2 / name for name in ('src', 'Jet2Decomp/src', 'x64', 'host', 'tools', 'build.py')]
    found = [path for top in [*clone, paths.xdk, config.PORT / 'engine']
             for path in ([top] if top.is_file() else top.rglob('*'))]
    found += [path for path in config.PORT.rglob('*.py') if 'tests' not in path.relative_to(config.PORT).parts]
    for path in sorted(found):
        if path.is_file():
            digest.update(f'{path}\0'.encode() + hashlib.sha256(path.read_bytes()).digest())
    return digest.hexdigest()


def prepare(build, paths):
    """Builds paths.source from nothing but Jet2's files (the copy is redone each time: patches are not repeated on
    patched text)."""
    if paths.source.exists():
        if paths.out not in paths.source.parents:
            raise SystemExit(f'shadow: {paths.source} is not inside the output folder')
        shutil.rmtree(paths.source)
    paths.source.mkdir(parents=True)

    build.SHADOW = paths.source
    edits, fixes = selected_edits(build, paths)
    build.x64_edits = lambda: (edits, fixes)
    build.x64_rewrite = make_rewrite(build)
    build.sync_shadow()
    # sync_shadow copies the overlays; the two SSE ones give way to the engine's NEON versions.
    for rel in choice.DROPPED_OVERLAYS:
        (paths.source / rel).unlink()
    skipped = apply_patch_source(paths.source)
    copy_engine(paths.source)
    return skipped


def prepare_host(paths):
    """Copies of the host files that HOST_EDITS changes; every other host file is compiled where it is."""
    if paths.host_patched.exists():
        if paths.out not in paths.host_patched.parents:
            raise SystemExit(f'shadow: {paths.host_patched} is not inside the output folder')
        shutil.rmtree(paths.host_patched)
    paths.host_patched.mkdir()
    # A quoted include looks in the including file's folder first, so every host file that includes the edited gpu.h or
    # xd3d.h is compiled from the copies' folder too; otherwise it would see the clone's gpu::Draw.
    edited = {edit[0] for edit in choice.HOST_EDITS}
    headers = re.compile(r'^#include "(?:gpu|xd3d)\.h"', re.M)
    edited |= {p.name for p in paths.host_source.glob('*.cpp') if headers.search(p.read_text(encoding='latin-1'))}
    for name in sorted(edited):
        shutil.copyfile(paths.host_source / name, paths.host_patched / name)
    for name, old, new, count, why in choice.HOST_EDITS:
        patch_source.replace(paths.host_patched / name, old, new, count, why)


def layout_checks(paths):
    """How many of the game's x86 layout checks are in the shadow tree and active."""
    pattern = re.compile(r'^[ \t]*typedef char \w+\[.*\? 1 : -1\];|^[ \t]*static_assert\(\s*(?:sizeof|offsetof)', re.M)
    return sum(len(pattern.findall(p.read_text(encoding='latin-1')))
               for p in paths.source.rglob('*') if p.suffix in ('.c', '.cpp', '.h', '.hpp'))
