#!/usr/bin/env python3
"""The build's steps for the device thread: jet2/port/build/calls_step.py and what compiler.py, flags.py, units.py,
config.py, vita_build.py and abi_check.py make of it (spec M30-D2; plan M30b task B3). No compiler runs on Jet2's
files: the compiler's commands are recorded. The tests that assemble or ask for the flags are skipped without VitaSDK.
Run through jet2/port/tests/calls/run_py.sh."""
import contextlib
import hashlib
import io
import json
import os
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

PORT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(PORT / 'build'))
import abi_check  # noqa: E402
import calls_step  # noqa: E402
import compiler  # noqa: E402
import config  # noqa: E402
import flags  # noqa: E402
import units  # noqa: E402
import vita_build  # noqa: E402

SDK = Path(os.environ.get('VITASDK', '/usr/local/vitasdk'))
HAVE_SDK = (SDK / 'bin' / 'arm-vita-eabi-gcc').is_file()


class FakePaths:
    """What the build's steps ask of config.Paths, with the folders in a temporary one."""

    def __init__(self, root):
        self.out = root / 'out'
        self.jet2 = root / 'jet2'
        self.host_source = self.jet2 / 'host'
        self.host_patched = self.out / 'host_patched'
        self.source = self.out / 'src'
        self.objects = self.out / 'obj'
        self.logs = self.out / 'log'
        self.xdk_copy = self.out / 'xdk'
        self.sdk = SDK
        self.jobs = 2
        for folder in (self.host_source / 'posix', self.host_patched, self.source / 'JSRF', self.objects, self.logs):
            folder.mkdir(parents=True, exist_ok=True)

    def tool(self, name):
        return str(SDK / 'bin' / f'arm-vita-eabi-{name}')


class Case(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory(prefix='jet2-calls-build-')
        self.addCleanup(folder.cleanup)
        self.root = Path(folder.name)
        self.paths = FakePaths(self.root)

    def fake_port(self):
        """config.PORT in the temporary folder, with a calls/ header in it: what the keys and the unit list read."""
        port = self.root / 'port'
        for name in ('calls/records.h', 'calls/engine.cpp', 'calls/platform_std.cpp', 'gxm/textures.cpp',
                     'platform/src/device.cpp'):
            (port / name).parent.mkdir(parents=True, exist_ok=True)
            (port / name).write_text('// stand-in\n')
        patch = mock.patch.object(config, 'PORT', port)
        patch.start()
        self.addCleanup(patch.stop)
        return port


class Steps(Case):
    def test_the_calls_list_is_the_last_patch_list(self):
        self.assertEqual(config.PATCH_LISTS[-1], PORT / 'calls' / 'calls_patches.py')

    def test_prepare_writes_the_three_files(self):
        folder = calls_step.prepare(self.paths)
        self.assertEqual(folder, self.paths.out / 'calls')
        for name in ('rename.h', 'waiting_names.h', 'trampolines.S'):
            self.assertTrue((folder / name).is_file(), name)

    def test_the_forced_header_goes_to_the_device_layers_units_only(self):
        forced = ['-include', str(self.paths.out / 'calls' / 'rename.h')]
        for folder in (self.paths.host_patched, self.paths.host_source):
            for name in ('device.cpp', 'textures.cpp', 'shaders.cpp'):
                self.assertEqual(calls_step.forced_header(self.paths, folder / name), forced, folder / name)
        for other in (self.paths.host_patched / 'window.cpp', self.paths.host_source / 'posix' / 'kernel.cpp',
                      PORT / 'gxm' / 'textures.cpp', PORT / 'platform' / 'src' / 'device.cpp',
                      self.paths.source / 'JSRF' / 'device.cpp'):
            self.assertEqual(calls_step.forced_header(self.paths, other), [], other)

    def test_the_keys_follow_the_generated_header_and_calls_headers(self):
        port = self.fake_port()
        calls_step.prepare(self.paths)
        device = self.paths.host_patched / 'device.cpp'
        host = self.paths.host_source / 'window.cpp'
        ports = [port / 'calls' / 'engine.cpp', port / 'gxm' / 'textures.cpp']
        others = [port / 'platform' / 'src' / 'device.cpp', self.paths.source / 'JSRF' / 'a.cpp']
        all_units = [device, host, *ports, *others]

        def keys():
            return {unit: calls_step.key_bytes(self.paths, unit) for unit in all_units}

        def changed_by(path):
            before = keys()
            path.write_text(path.read_text() + '// changed\n')
            return {unit for unit, data in keys().items() if data != before[unit]}

        for unit in others:
            self.assertEqual(calls_step.key_bytes(self.paths, unit), b'', unit)
        self.assertEqual(changed_by(self.paths.out / 'calls' / 'rename.h'), {device})
        self.assertEqual(changed_by(port / 'calls' / 'records.h'), {device, host, *ports})
        self.assertEqual(changed_by(self.paths.out / 'calls' / 'waiting_names.h'), {device, host, *ports})

    def test_the_port_units_include_calls_but_not_the_pc_tests_platform(self):
        port = self.fake_port()
        found = units.port_units()
        self.assertIn(port / 'calls' / 'engine.cpp', found)
        self.assertNotIn(port / 'calls' / 'platform_std.cpp', found)

    def test_a_check_that_fails_stops_the_build(self):
        printed = io.StringIO()
        with contextlib.redirect_stdout(printed):
            with mock.patch.object(calls_step.check_entries, 'run', return_value=(['broken'], ['odd'])):
                with self.assertRaises(SystemExit):
                    calls_step.check(self.paths, [])
            with mock.patch.object(calls_step.check_entries, 'run', return_value=([], ['odd'])) as run:
                calls_step.check(self.paths, ['objects'])
        run.assert_called_once_with(self.paths, ['objects'])
        self.assertEqual(printed.getvalue().splitlines(), [
            'calls: odd', 'calls: broken', 'calls: odd', "calls: the device layer's entries match calls/entries.py"])

    @unittest.skipUnless(HAVE_SDK, 'no VitaSDK')
    def test_the_trampolines_are_assembled_into_the_build_folder(self):
        calls_step.prepare(self.paths)
        obj = calls_step.trampolines(self.paths)
        self.assertEqual(obj, self.paths.out / 'calls' / 'trampolines.o')
        listing = subprocess.run([self.paths.tool('nm'), '-g', '--defined-only', str(obj)], capture_output=True,
                                 text=True, check=True).stdout
        self.assertIn(' T D3DDevice_Reset\n', listing)
        # the split entries are functions of jet2/port/calls: a trampoline of the same name would not link
        for _, name, kind, _ in calls_step.check_entries.entries.ENTRIES:
            if kind == 'split':
                self.assertNotIn(f' T {name}\n', listing)

    @unittest.skipUnless(HAVE_SDK, 'no VitaSDK')
    def test_the_host_and_port_units_find_the_names_table(self):
        self.paths.jet2.mkdir(exist_ok=True)
        (self.paths.jet2 / 'VERSION').write_text('1.0\n')
        self.assertIn(f'-I{self.paths.out / "calls"}', flags.host(self.paths))


class FakeBuild:
    """Jet2's build.py as far as compile_all asks: a unit includes nothing but itself."""

    def closure(self, path, seen):
        seen.add(path)
        return seen


class Compile(Case):
    def setUp(self):
        super().setUp()
        self.commands = []
        calls_step.prepare(self.paths)
        self.device = self.paths.host_patched / 'device.cpp'
        self.window = self.paths.host_source / 'window.cpp'
        self.game = self.paths.source / 'JSRF' / 'a.cpp'
        for source in (self.device, self.window, self.game):
            source.write_text('// a unit\n')

        def record(command, log):
            self.commands.append([str(word) for word in command])
            if '-o' in command:
                Path(command[command.index('-o') + 1]).write_text('object')
            return True

        for target, replacement in ((compiler, 'run'), (units, 'host_units'), (units, 'game_units'),
                                    (flags, 'host'), (flags, 'game')):
            value = {'run': record, 'host_units': lambda paths: [self.device, self.window],
                     'game_units': lambda paths: [self.game], 'host': lambda paths: ['-DHOST'],
                     'game': lambda paths: ['-DGAME']}[replacement]
            patch = mock.patch.object(target, replacement, value)
            patch.start()
            self.addCleanup(patch.stop)

    def compiled(self, kind):
        """The sources compile_all compiles now, with their commands."""
        self.commands.clear()
        compiler.compile_all(FakeBuild(), self.paths, kind)
        return {command[command.index('-c') + 1]: command for command in self.commands if '-c' in command}

    def test_only_the_device_layer_is_compiled_with_the_forced_header(self):
        found = self.compiled('host')
        rename = str(self.paths.out / 'calls' / 'rename.h')
        self.assertEqual(found[str(self.device)][1:4], ['-DHOST', '-include', rename])
        self.assertNotIn(rename, found[str(self.window)])

    def test_a_changed_rename_builds_the_device_layer_again(self):
        self.compiled('host')
        self.assertEqual(self.compiled('host'), {})
        rename = self.paths.out / 'calls' / 'rename.h'
        rename.write_text(rename.read_text() + '// a new name\n')
        self.assertEqual(set(self.compiled('host')), {str(self.device)})

    def test_a_game_units_key_is_what_it_was_before_the_calls(self):
        self.compiled('game')
        stamp = (self.paths.objects / 'game' / 'JSRF__a.cpp.key').read_text()
        expected = hashlib.sha256(json.dumps(['-DGAME', *compiler.last_step()]).encode())
        expected.update(compiler.shared_digest(self.paths))
        expected.update(str(self.game.resolve()).encode())
        expected.update(self.game.read_bytes())
        self.assertEqual(stamp, expected.hexdigest())


class AbiCheck(Case):
    """abi_check.py compiles every unit with the build's flags: the renames are among them."""

    def test_the_device_layer_is_compiled_with_the_forced_header_there_too(self):
        device = self.paths.host_patched / 'device.cpp'
        port = PORT / 'gxm' / 'textures.cpp'
        commands = {}

        def emit(job):
            commands[job[1]] = job[0]
            return job[1], []

        replaced = [(abi_check, 'emit', emit), (abi_check.config, 'Paths', lambda: self.paths),
                    (abi_check.units, 'game_units', lambda paths: []),
                    (abi_check.units, 'host_units', lambda paths: [device]),
                    (abi_check.units, 'platform_units', lambda: []), (abi_check.units, 'port_units', lambda: [port]),
                    (abi_check.flags, 'host', lambda paths: ['-DHOST']),
                    (abi_check.flags, 'platform', lambda paths: [])]
        for target, name, value in replaced:
            patch = mock.patch.object(target, name, value)
            patch.start()
            self.addCleanup(patch.stop)
        with self.assertRaises(SystemExit) as raised:
            abi_check.main()
        self.assertEqual(raised.exception.code, 0)
        self.assertEqual(commands[device], ['clang++', '-DHOST', '-include',
                                            str(self.paths.out / 'calls' / 'rename.h')])
        self.assertEqual(commands[port], ['clang++', '-DHOST'])


class Wiring(Case):
    """vita_build.py's order, with every step that needs Jet2 or a compiler replaced."""

    def test_prepare_then_compile_then_trampolines_then_the_check_then_the_link(self):
        steps = []

        def step(name, result=None):
            def recorded(*args):
                steps.append((name, args))
                return result
            return recorded

        def compile_all(build, paths, kind):
            steps.append(('compile ' + kind, ()))
            return [f'{kind}.o'], {}

        replaced = [(vita_build.jet2_scripts, 'load_jet2_build', step('load', FakeBuild())),
                    (vita_build.shadow, 'prepare', step('shadow', [])),
                    (vita_build.shadow, 'prepare_host', step('host copies')),
                    (vita_build.shadow, 'layout_checks', step('layout', 0)),
                    (vita_build.virtual_alias, 'write', step('alias')), (vita_build.xdk, 'prepare', step('xdk')),
                    (vita_build.compiler, 'compile_all', compile_all),
                    (vita_build.report, 'compile_failures', step('failures')),
                    (vita_build.calls_step, 'prepare', step('calls prepare')),
                    (vita_build.calls_step, 'trampolines', step('trampolines', 'trampolines.o')),
                    (vita_build.calls_step, 'check', step('check')),
                    (vita_build.config, 'Paths', lambda: self.paths), (vita_build.config, 'GAME_LTO', False),
                    (vita_build.link, 'attempt', step('link', 0))]
        for target, name, value in replaced:
            patch = mock.patch.object(target, name, value)
            patch.start()
            self.addCleanup(patch.stop)
        with mock.patch.object(sys, 'argv', ['vita_build.py']), self.assertRaises(SystemExit) as raised:
            vita_build.main()
        self.assertEqual(raised.exception.code, 0)
        order = [name for name, _ in steps]
        self.assertLess(order.index('calls prepare'), order.index('compile game'))
        self.assertLess(order.index('compile port'), order.index('trampolines'))
        self.assertLess(order.index('check'), order.index('link'))
        checked = dict(steps)['check'][1]
        self.assertEqual(checked, ['game.o', 'host.o', 'platform.o', 'port.o', 'trampolines.o'])
        self.assertIn('trampolines.o', dict(steps)['link'][3])


if __name__ == '__main__':
    unittest.main()
