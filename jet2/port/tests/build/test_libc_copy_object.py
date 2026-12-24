#!/usr/bin/env python3
"""The program's own memcpy, memmove, memset and memcmp (platform/src/vita/libc_copy_vita.cpp), compiled as the build
compiles the platform layer. Run in WSL with clang 18 and VitaSDK:

    python3 jet2/port/tests/build/test_libc_copy_object.py

A C library function written in C++ has one trap: the compiler may turn part of its body into a call of the very
function being defined (a copy it does not expand in line, a loop it takes for a fill), and the program then calls
itself until the stack ends. The object is therefore read back: it must define every name the program and the
compiler call, and its code may call nothing but the kernel library's three functions.
"""
import re
import shutil
import subprocess
import sys
import tempfile
import types
import unittest
from pathlib import Path

PORT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(PORT / 'build'))
import flags  # noqa: E402

SDK = Path('/usr/local/vitasdk')
SOURCE = PORT / 'platform' / 'src' / 'vita' / 'libc_copy_vita.cpp'

# The C names, and the ARM run-time ABI's: the compiler calls those for the copies and fills it makes itself.
DEFINED = ['memcpy', 'memmove', 'memset', 'memcmp',
           *[f'__aeabi_{name}{width}' for name in ('memcpy', 'memmove', 'memset', 'memclr') for width in ('', '4', '8')]]
KERNEL = {'sceClibMemcpy', 'sceClibMemmove', 'sceClibMemset'}


@unittest.skipUnless(shutil.which('clang++') and (SDK / 'bin' / 'arm-vita-eabi-nm').exists(),
                     'needs clang and VitaSDK')
class LibcCopyObject(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.folder = tempfile.TemporaryDirectory()
        cls.object = Path(cls.folder.name) / 'libc_copy_vita.o'
        paths = types.SimpleNamespace(sdk=SDK)   # all that flags.platform reads of the build's paths
        command = ['clang++', *flags.platform(paths), '-c', str(SOURCE), '-o', str(cls.object)]
        done = subprocess.run(command, capture_output=True, text=True)
        if done.returncode:
            raise AssertionError(f'the unit does not compile:\n{done.stderr[:3000]}')
        nm = subprocess.run([SDK / 'bin' / 'arm-vita-eabi-nm', cls.object], capture_output=True, text=True, check=True)
        cls.symbols = {line.split()[-1]: line.split()[-2] for line in nm.stdout.splitlines() if line.split()}
        dump = subprocess.run([SDK / 'bin' / 'arm-vita-eabi-objdump', '-d', '-r', cls.object],
                              capture_output=True, text=True, check=True)
        cls.disassembly = dump.stdout

    @classmethod
    def tearDownClass(cls):
        cls.folder.cleanup()

    def functions(self):
        """Each function's lines of disassembly, relocations included, by name."""
        found, name = {}, None
        for line in self.disassembly.splitlines():
            head = re.match(r'^[0-9a-f]+ <([^>]+)>:', line)
            if head:
                name = head.group(1)
                found[name] = []
            elif name:
                found[name].append(line)
        return found

    def test_every_name_is_defined_as_code(self):
        for name in DEFINED:
            self.assertEqual(self.symbols.get(name), 'T', f'{name} is not a function this object defines')

    def test_the_code_calls_only_the_kernel_library(self):
        # every relocation of a branch names what the code calls or jumps to
        for name, lines in self.functions().items():
            for line in lines:
                reloc = re.search(r'R_ARM_(?:THM_)?(?:CALL|JUMP24|JUMP19|PC24|PLT32)\s+(\S+)', line)
                if not reloc or name not in DEFINED:
                    continue
                self.assertIn(reloc.group(1), KERNEL, f'{name} calls {reloc.group(1)}')

    def test_no_defined_function_branches_to_another_of_the_names(self):
        # a call inside the object needs no relocation: the disassembly names its target. `<name+0x20>` is a jump
        # within a function, `<name>` its start.
        for name, lines in self.functions().items():
            if name not in DEFINED:
                continue
            for line in lines:
                target = re.search(r'\sbl?x?(?:\.[wn])?\s+[0-9a-f]+ <([^>+]+)>', line)
                if target:
                    self.assertNotIn(target.group(1), DEFINED, f'{name} branches to {target.group(1)}')

    def test_memcmp_calls_nothing(self):
        lines = self.functions()['memcmp']
        self.assertEqual([line for line in lines if re.search(r'R_ARM_|\sblx?\s', line)], [])

    def test_a_small_size_never_leaves_the_function(self):
        # memcpy's only way out of the object is the jump for a large size
        calls = [line for line in self.functions()['memcpy'] if re.search(r'R_ARM_\w+\s+sceClib', line)]
        self.assertEqual(len(calls), 1, calls)
        self.assertIn('sceClibMemcpy', calls[0])


if __name__ == '__main__':
    unittest.main()
