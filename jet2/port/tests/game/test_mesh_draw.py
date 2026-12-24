"""Writes CBufferEntryList::DrawEntryRange without and with the edit of jet2/port/game/mesh_patches.py, and the buffer
methods of MUSASHI/DeviceCaps.cpp that it calls, and builds and runs test_mesh_draw.cpp on them. The texts are Jet2's, so
they are written into a temporary folder under $HOME/.cache, never inside the repository, and deleted."""
import runpy
import subprocess
import sys
import tempfile
from pathlib import Path

TESTS = Path(__file__).resolve().parent
PATCHES = runpy.run_path(str(TESTS / 'test_game_patches.py'), run_name='mesh_draw')
shadow_text, function_text = PATCHES['shadow_text'], PATCHES['function_text']
MESH = runpy.run_path(str(TESTS.parents[1] / 'game' / 'mesh_patches.py'))

CDRAW = MESH['CDRAW']
SIGNATURE = 'void __stdcall CBufferEntryList::DrawEntryRange('
METHODS = ['HRESULT __stdcall CBufferBase::SetStreamSource(', 'HRESULT __stdcall CBufferBase::SelectVertexShader(',
           'HRESULT __stdcall CBufferBase::DrawIndexedTriangleList(',
           'HRESULT __stdcall CBufferBase::DrawIndexedTriangleStrip(']


def without_edit(text):
    (name, old, new, count, why), = MESH['GAME_EDITS']
    assert name == CDRAW and text.count(new) == count, f'{name}: {text.count(new)} of the {count} places of the edit'
    return text.replace(new, old)


def main():
    patched_unit = shadow_text(CDRAW)
    patched = function_text(patched_unit, SIGNATURE)
    original = function_text(without_edit(patched_unit), SIGNATURE)
    assert original != patched
    caps = shadow_text('MUSASHI/DeviceCaps.cpp')
    methods = '\n\n'.join(function_text(caps, signature) for signature in METHODS)
    cache = Path.home() / '.cache'
    cache.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(prefix='jet2-mesh-draw-', dir=cache) as folder:   # deleted at the end
        out = Path(folder)
        for name, text, scope in (('original', original, 'Original'), ('patched', patched, 'Patched')):
            (out / f'{name}.inc').write_bytes(text.replace('CBufferEntryList::', f'{scope}::').encode('latin-1'))
        (out / 'methods.inc').write_bytes(methods.encode('latin-1'))
        subprocess.run(['g++', '-std=c++17', '-O1', '-g', '-Wall', '-Wextra', '-Werror', '-Wno-unused-function',
                        '-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-I', str(out),
                        str(TESTS / 'test_mesh_draw.cpp'), '-o', str(out / 'mesh_draw')], check=True)
        return subprocess.run([str(out / 'mesh_draw')]).returncode


if __name__ == '__main__':
    sys.exit(main())
