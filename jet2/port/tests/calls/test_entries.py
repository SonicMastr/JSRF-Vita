#!/usr/bin/env python3
"""The table of the device layer's entries (jet2/port/calls/entries.py), what generate.py writes from it, and
check_entries.py (spec M30-D1, D2). Run through jet2/port/tests/calls/run_py.sh. The tests that
assemble or compile are skipped without VitaSDK."""
import collections
import os
import re
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

PORT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(PORT / 'calls'))
import check_entries  # noqa: E402
import entries  # noqa: E402
import generate  # noqa: E402

SDK = Path(os.environ.get('VITASDK', '/usr/local/vitasdk'))
RENAMED = ('recorded', 'game', 'waiting', 'waiting_cxx', 'split')


def tool(name):
    return str(SDK / 'bin' / f'arm-vita-eabi-{name}')


HAVE_SDK = Path(tool('gcc')).is_file()


def of_kind(*kinds):
    return [entry for entry in entries.ENTRIES if entry[2] in kinds]


def run(*command):
    return subprocess.run([str(c) for c in command], capture_output=True, text=True, check=True).stdout


def symbols_of(obj):
    """({defined global names}, {undefined names}) of one object."""
    defined, undefined = set(), set()
    for line in run(tool('nm'), '-g', obj).splitlines():
        parts = line.split()
        if len(parts) == 2 and parts[0] == 'U':
            undefined.add(parts[1])
        elif len(parts) == 3:
            defined.add(parts[2])
    return defined, undefined


class Table(unittest.TestCase):
    def test_every_symbol_of_the_survey_is_there_once(self):
        symbols = [symbol for symbol, _, _, _ in entries.ENTRIES]
        self.assertEqual(len(symbols), 140)
        self.assertEqual([s for s, n in collections.Counter(symbols).items() if n > 1], [])

    def test_every_entry_has_a_known_kind_and_a_reason(self):
        for symbol, name, kind, reason in entries.ENTRIES:
            self.assertIn(kind, entries.KINDS, symbol)
            self.assertTrue(name, symbol)
            self.assertTrue(reason.strip().endswith('.'), f'{symbol}: {reason!r}')

    def test_counts_by_kind(self):
        counts = collections.Counter(kind for _, _, kind, _ in entries.ENTRIES)
        self.assertEqual(dict(counts), {'direct': 75, 'recorded': 23, 'game': 1, 'split': 7, 'waiting': 24,
                                        'waiting_cxx': 4, 'not_an_entry': 6})

    def test_a_c_entry_is_named_by_its_symbol_and_a_cxx_one_by_its_source_name(self):
        for symbol, name, kind, _ in entries.ENTRIES:
            if kind == 'not_an_entry':
                continue
            if symbol.startswith('_Z'):
                self.assertIn(f'{len(name)}{name}', symbol)
            else:
                self.assertEqual(symbol, name)

    def test_the_calls_the_plan_names_are_in_their_classes(self):
        kinds = {symbol: kind for symbol, _, kind, _ in entries.ENTRIES}
        for symbol, kind in (('D3DDevice_DrawVertices', 'recorded'), ('HostEndScene', 'recorded'),
                             ('D3DDevice_GetTransform', 'game'), ('D3DDevice_Swap', 'split'),
                             ('HostSkipDraw', 'split'), ('HostShrinkScene', 'recorded'),
                             ('HostBoostPicture', 'recorded'),
                             ('XGSetSurfaceHeader', 'waiting'),
                             ('_Z18HostHdrPeakChangedv', 'waiting_cxx'), ('D3DDevice_SetPixelShader', 'direct'),
                             ('D3DDevice_SetRenderState_Simple', 'direct'), ('g_burstRequested', 'not_an_entry')):
            self.assertEqual(kinds[symbol], kind, symbol)

    def test_the_split_entries_and_the_ones_made_direct_are_in_their_classes(self):
        by_symbol = {symbol: (kind, reason) for symbol, _, kind, reason in entries.ENTRIES}
        for symbol, decision in (('D3DVertexBuffer_Lock', 'M30-D13'), ('D3DResource_Release', 'M30-D14'),
                                 ('D3DDevice_SetRenderTarget', 'M30-D14'), ('HostWindowBar', 'M30-D15'),
                                 ('HostHudBar', 'M30-D15'), ('D3DDevice_Swap', 'M30-D20'),
                                 ('HostSkipDraw', 'M30-D21')):
            kind, reason = by_symbol[symbol]
            self.assertEqual(kind, 'split', symbol)
            self.assertIn(decision, reason, symbol)
        for symbol in ('D3DResource_AddRef', 'D3DDevice_GetBackBuffer', 'D3DDevice_GetDepthStencilSurface',
                       'D3DTexture_GetSurfaceLevel'):
            kind, reason = by_symbol[symbol]
            self.assertEqual(kind, 'direct', symbol)
            self.assertIn('M30-D14', reason, symbol)

    def test_the_functions_the_edits_add(self):
        for name in ('jet2dev_single_stream', 'jet2dev_bind_targets', 'jet2dev_bound_targets', 'jet2game_bar',
                     'jet2dev_present', 'jet2dev_frame_flags', 'jet2game_frame_flags', 'jet2game_tick_rate_pending',
                     'jet2game_take_parent'):
            self.assertIn(name, entries.ADDED_BY_EDITS)

    def test_the_renamed_data_and_game_functions(self):
        self.assertEqual(entries.RENAMED_DATA, [('D3D__RenderState', 'jet2dev_RenderState'),
                                                ('D3D__TextureState', 'jet2dev_TextureState'),
                                                ('D3D__IndexData', 'jet2dev_IndexData')])
        self.assertEqual(entries.RENAMED_GAME_FUNCTIONS, ['HostCurrentDrawAction', 'HostDrawActionObject'])


class Generated(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.folder = tempfile.TemporaryDirectory(prefix='jet2-calls-gen-')
        cls.out = Path(cls.folder.name)
        generate.write(cls.out)

    @classmethod
    def tearDownClass(cls):
        cls.folder.cleanup()

    def defines(self):
        text = (self.out / 'rename.h').read_text(encoding='utf-8')
        return [(m.group(1), m.group(2)) for m in re.finditer(r'^#define (\w+) (\w+)$', text, re.M)]

    def test_the_forced_header_renames_the_entries_the_game_functions_and_the_data(self):
        defines = self.defines()
        self.assertEqual(len(defines), 23 + 1 + 24 + 4 + 7 + 2 + 3)
        self.assertEqual(len(dict(defines)), len(defines))
        renamed = dict(defines)
        data = dict(entries.RENAMED_DATA)
        names = [name for _, name, _, _ in of_kind(*RENAMED)] + entries.RENAMED_GAME_FUNCTIONS
        self.assertEqual(set(renamed), set(names) | set(data))
        for name in names:
            self.assertEqual(renamed[name], f'jet2dev_{name}')
        for name, new in data.items():
            self.assertEqual(renamed[name], new)
        for _, name, _, _ in of_kind('direct'):
            self.assertNotIn(name, renamed)

    def test_every_waiting_c_entry_has_a_trampoline_with_its_index(self):
        text = (self.out / 'trampolines.S').read_text(encoding='utf-8')
        lines = re.findall(r'^\s+waiting (\w+), (\d+)$', text, re.M)
        self.assertEqual(len(lines), 24)
        self.assertEqual([int(index) for _, index in lines], list(range(24)))
        self.assertEqual([name for name, _ in lines], [name for _, name, _, _ in of_kind('waiting')])
        # a split entry is a function of ours, not a trampoline
        for _, name, _, _ in of_kind('split'):
            self.assertNotIn(f'waiting {name},', text)

    def test_the_names_table_has_the_c_entries_then_the_cxx_ones_then_the_split_ones(self):
        text = (self.out / 'waiting_names.h').read_text(encoding='utf-8')
        self.assertIn('#define JET2_WAITING_COUNT 35\n', text)
        array = text.split('kJet2WaitingNames[JET2_WAITING_COUNT] = {', 1)[1].split('};', 1)[0]
        names = re.findall(r'"(\w+)"', array)
        self.assertEqual(names, [name for _, name, _, _ in of_kind('waiting')] +
                         [name for _, name, _, _ in of_kind('waiting_cxx')] +
                         [name for _, name, _, _ in of_kind('split')])
        self.assertEqual(len(names), 35)
        self.assertEqual(sorted(names[-7:]), ['D3DDevice_SetRenderTarget', 'D3DDevice_Swap', 'D3DResource_Release',
                                              'D3DVertexBuffer_Lock', 'HostHudBar', 'HostSkipDraw', 'HostWindowBar'])
        indexes = {m.group(1): int(m.group(2))
                   for m in re.finditer(r'^#define JET2_WAITING_(?!COUNT)(\w+) (\d+)$', text, re.M)}
        self.assertEqual(indexes, {name: n for n, name in enumerate(names)})

    def test_writing_again_leaves_unchanged_files_alone(self):
        files = [self.out / name for name in ('rename.h', 'waiting_names.h', 'trampolines.S')]
        for path in files:
            os.utime(path, ns=(10**9, 10**9))
        generate.write(self.out)
        self.assertEqual([path.stat().st_mtime_ns for path in files], [10**9] * 3)
        (self.out / 'rename.h').write_text('changed\n', encoding='utf-8')
        generate.write(self.out)
        self.assertIn('#define D3DDevice_Swap jet2dev_D3DDevice_Swap\n', (self.out / 'rename.h').read_text())

    @unittest.skipUnless(HAVE_SDK, 'no VitaSDK')
    def test_the_names_table_compiles(self):
        unit = self.out / 'names_unit.cpp'
        unit.write_text('#include "waiting_names.h"\n'
                        'static_assert(JET2_WAITING_COUNT == sizeof kJet2WaitingNames / sizeof *kJet2WaitingNames, '
                        '"");\n'
                        'const char * first(void) { return kJet2WaitingNames[JET2_WAITING_HostSetVSync]; }\n')
        run(tool('g++'), '-std=gnu++17', '-Wall', '-Wextra', '-Werror', '-I', self.out, '-c', unit, '-o',
            self.out / 'names_unit.o')

    @unittest.skipUnless(HAVE_SDK, 'no VitaSDK')
    def test_the_trampolines_assemble_to_the_real_names_and_need_the_renamed_ones(self):
        obj = self.out / 'trampolines.o'
        run(tool('gcc'), '-c', '-mcpu=cortex-a9', '-mfpu=neon', '-mfloat-abi=hard', self.out / 'trampolines.S',
            '-o', obj)
        defined, undefined = symbols_of(obj)
        names = [name for _, name, _, _ in of_kind('waiting')]
        self.assertEqual(defined, set(names))
        self.assertEqual(undefined, {f'jet2dev_{name}' for name in names} | {'jet2_calls_enter_waiting'})
        listing = run(tool('objdump'), '-dr', '--no-show-raw-insn', obj)
        first = listing.split(f'<{names[0]}>:', 1)[1].split('\n\n', 1)[0]
        for instruction in ('push', 'vpush\t{d0-d7}', 'jet2_calls_enter_waiting', 'vpop\t{d0-d7}', 'pop'):
            self.assertIn(instruction, first)
        # a branch that reaches any address (the narrow b reaches 2 KB, the linker would refuse it)
        self.assertEqual(listing.count('R_ARM_THM_JUMP24\tjet2dev_'), len(names))
        self.assertNotIn('R_ARM_THM_JUMP11', listing)

    @unittest.skipUnless(HAVE_SDK, 'no VitaSDK')
    def test_the_forced_header_renames_the_cxx_functions_to_what_the_check_expects(self):
        unit = self.out / 'cxx_unit.cpp'
        unit.write_text('void HostSetVSync(bool on) { (void)on; }\nint HostMaxSamples() { return 0; }\n'
                        'void HostHdrChanged() {}\nvoid HostHdrPeakChanged() {}\n')
        symbols = [symbol for symbol, _, _, _ in of_kind('waiting_cxx')]
        for forced, expected in (([], set(symbols)),
                                 (['-include', self.out / 'rename.h'],
                                  {check_entries.renamed_symbol(s) for s in symbols})):
            obj = self.out / 'cxx_unit.o'
            run(tool('g++'), '-std=gnu++17', *forced, '-c', unit, '-o', obj)
            self.assertEqual(symbols_of(obj)[0], expected)


def listing():
    """What nm says of a correctly built port: (the global names the device layer defines, the names other objects
    need). Every entry is used by someone; the renamed ones are defined under jet2dev_ and used by our files too."""
    defined, used = set(), set()
    for symbol, _, kind, _ in entries.ENTRIES:
        used.add(symbol)
        if kind in RENAMED:
            symbol = check_entries.renamed_symbol(symbol)
            used.add(symbol)
        defined.add(symbol)
    for symbol in entries.ADDED_BY_EDITS:
        defined.add(symbol)
        used.add(symbol)
    return defined, used


class Check(unittest.TestCase):
    def test_renamed_symbol(self):
        self.assertEqual(check_entries.renamed_symbol('D3DDevice_Swap'), 'jet2dev_D3DDevice_Swap')
        self.assertEqual(check_entries.renamed_symbol('_Z12HostSetVSyncb'), '_Z20jet2dev_HostSetVSyncb')

    def test_a_listing_made_from_the_table_passes(self):
        defined, used = listing()
        self.assertEqual(check_entries.problems(defined, used), [])
        self.assertEqual(check_entries.unused(used), [])

    def test_a_symbol_nobody_listed_fails(self):
        defined, used = listing()
        for new in ('D3DDevice_NewThing', 'jet2dev_D3DDevice_SetPixelShader', '_Z8HostNewsv'):
            lines = check_entries.problems(defined | {new}, used | {new})
            self.assertEqual(len(lines), 1, lines)
            self.assertIn(new, lines[0])
            self.assertIn('entries.py', lines[0])
        # a symbol nobody outside uses is the device layer's own business
        self.assertEqual(check_entries.problems(defined | {'D3DDevice_NewThing'}, used), [])

    def test_the_runtime_code_a_compiler_emits_is_no_entry(self):
        defined, used = listing()
        runtime = {'_ZNSt6vectorIiSaIiEE17_M_realloc_insertIJiEEEvN9__gnu_cxx17__normal_iteratorIPiS1_EEDpOT_',
                   '_ZSt4moveIiEONSt16remove_referenceIT_E4typeEOS1_', '_ZNKSt6vectorIiSaIiEE4sizeEv',
                   '_ZN9__gnu_cxx13new_allocatorIiE8allocateEjPKv', '__clang_call_terminate'}
        self.assertEqual(check_entries.problems(defined | runtime, used | runtime), [])

    def test_a_rename_that_did_not_happen_fails(self):
        defined, used = listing()
        for symbol in ('D3DDevice_SetTransform', 'D3DDevice_Swap', '_Z12HostSetVSyncb', 'D3DDevice_GetTransform',
                       'D3DDevice_SetRenderTarget', 'HostHudBar'):
            without = defined - {check_entries.renamed_symbol(symbol)}
            lines = check_entries.problems(without | {symbol}, used)
            self.assertEqual(len(lines), 1, lines)
            self.assertIn(f'{symbol} is still defined under its real name', lines[0])

    def test_a_function_jet2_no_longer_has_fails(self):
        defined, used = listing()
        for symbol in ('D3DDevice_CopyRects', 'D3DDevice_End', '_Z14HostMaxSamplesv', 'D3DVertexBuffer_Lock'):
            renamed = check_entries.renamed_symbol(symbol)
            lines = check_entries.problems(defined - {renamed}, used)
            self.assertEqual(len(lines), 1, lines)
            self.assertIn(f'{renamed} is not defined by the device layer', lines[0])

    def test_an_entry_nobody_uses_is_only_a_warning(self):
        defined, used = listing()
        used.discard('D3DDevice_AddRef')
        self.assertEqual(check_entries.problems(defined, used), [])
        lines = check_entries.unused(used)
        self.assertEqual(len(lines), 1, lines)
        self.assertIn('D3DDevice_AddRef', lines[0])
        self.assertTrue(lines[0].startswith('warning:'))


@unittest.skipUnless(HAVE_SDK, 'no VitaSDK')
class CheckObjects(unittest.TestCase):
    """run() over real objects, read with nm: the device layer's are host/{device,textures,shaders}.cpp.o."""

    class Tools:
        def tool(self, name):
            return tool(name)

    def setUp(self):
        folder = tempfile.TemporaryDirectory(prefix='jet2-calls-nm-')
        self.addCleanup(folder.cleanup)
        self.folder = Path(folder.name)

    def object(self, name, defines=(), needs=()):
        source = self.folder / (name.replace('/', '_') + '.s')
        source.write_text(''.join(f'\t.global "{s}"\n"{s}":\n\t.word 0\n' for s in defines) +
                          ''.join(f'\t.word "{s}"\n' for s in needs))
        obj = self.folder / name
        obj.parent.mkdir(exist_ok=True)
        run(tool('gcc'), '-c', source, '-o', obj)
        return obj

    def test_a_built_port_passes(self):
        defined, used = listing()
        device = [self.object('host/device.cpp.o', defines=sorted(defined)), self.object('host/textures.cpp.o'),
                  self.object('host/shaders.cpp.o')]
        others = [self.object('port/everything.o', needs=sorted(used))]
        self.assertEqual(check_entries.run(self.Tools(), device + others), ([], []))

    def test_a_port_unit_of_the_same_name_is_not_the_device_layer(self):
        # jet2/port/gxm/textures.cpp is not host/textures.cpp
        defined, used = listing()
        device = [self.object('host/device.cpp.o', defines=sorted(defined)), self.object('host/textures.cpp.o'),
                  self.object('host/shaders.cpp.o')]
        others = [self.object('port/textures.cpp.o', needs=sorted(used))]
        self.assertEqual(check_entries.run(self.Tools(), device + others), ([], []))

    def test_a_device_layer_object_that_did_not_compile_is_reported_alone(self):
        others = [self.object('port/everything.o', needs=['D3DDevice_Swap'])]
        failures, warnings = check_entries.run(self.Tools(), [self.object('host/device.cpp.o')] + others)
        self.assertEqual(warnings, [])
        self.assertEqual(len(failures), 2, failures)
        self.assertTrue(all('is missing' in line for line in failures), failures)


if __name__ == '__main__':
    unittest.main()
