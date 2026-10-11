import json
from pathlib import Path
import struct
import sys
import tempfile
import unittest
from combiner_bank import (ARGUMENTS, embed_bank, emitter_digest, generate_sources,
                           key_words, sha, tool_emitter, verify_bank)

REPO = Path(__file__).resolve().parents[2]
TOOL = None
if '--tool' in sys.argv:
    index = sys.argv.index('--tool')
    TOOL = Path(sys.argv[index + 1])
    del sys.argv[index:index + 2]


class CombinerBankTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        words = [0] * 42
        words[41] = 7
        self.key = struct.pack('<42I', *words)
        self.source = b'current synthetic emitted source\n'
        self.record = {'name': 'combiner_0000'}
        for suffix, field, data in [('key', 'key_sha256', self.key),
                                    ('frag.cg', 'source_sha256', self.source),
                                    ('frag.gxp', 'gxp_sha256', b'synthetic GXP'),
                                    ('frag.sdb', 'sdb_sha256', b'synthetic symbols')]:
            (self.root / ('combiner_0000.' + suffix)).write_bytes(data)
            self.record[field] = sha(data)
        self.identity = {'schema': 1, 'kind': 'nv2a-gxm-combiners',
                         'generator_sha256': 'b' * 64, 'emitter_sha256': emitter_digest(REPO),
                         'compiler_sha256': 'a' * 64, 'compiler_version': 'synthetic compiler',
                         'profile': 'sce_fp_psp2', 'arguments': ARGUMENTS,
                         'shaders': [self.record]}
        self.save()

    def save(self):
        (self.root / 'identity.json').write_text(json.dumps(self.identity), encoding='utf-8')

    def emit(self, key):
        return self.source if key == self.key else b'changed semantics\n'

    def test_exact_key_and_compiled_bytes_embed_without_rewriting(self):
        verified = verify_bank(self.root, REPO, self.emit)
        output = self.root / 'bank.cpp'
        embed_bank(verified, output)
        timestamp = output.stat().st_mtime_ns
        embed_bank(verified, output)
        self.assertEqual(timestamp, output.stat().st_mtime_ns)
        self.assertIn('alignas(16)', output.read_text())
        self.assertIn('0x00000007u', output.read_text())

    def test_invalid_key_domain_rejects(self):
        for index, value in [(34, 9), (36, 3), (39, 31), (41, 8)]:
            words = list(struct.unpack('<42I', self.key))
            words[index] = value
            with self.assertRaises(ValueError):
                key_words(struct.pack('<42I', *words))
        for key in [b'', self.key[:-1], self.key + bytes(4)]:
            with self.assertRaises(ValueError):
                key_words(key)

    def test_resigned_changed_source_still_rejects(self):
        changed = self.source + b'edited\n'
        (self.root / 'combiner_0000.frag.cg').write_bytes(changed)
        self.record['source_sha256'] = sha(changed)
        self.save()
        with self.assertRaisesRegex(ValueError, 'current emitter'):
            verify_bank(self.root, REPO, self.emit)

    def test_stale_profile_flags_emitter_and_identity_reject(self):
        for field, value in [('schema', True), ('profile', 'sce_vp_psp2'),
                             ('arguments', ['-O4']), ('emitter_sha256', '0' * 64),
                             ('compiler_sha256', None), ('compiler_version', '')]:
            with self.subTest(field=field):
                old = self.identity[field]
                self.identity[field] = value
                self.save()
                with self.assertRaises(ValueError):
                    verify_bank(self.root, REPO, self.emit)
                self.identity[field] = old

    def test_duplicate_keys_names_and_path_traversal_reject(self):
        for records in [[], [self.record, self.record], [dict(self.record, name='../escape')]]:
            self.identity['shaders'] = records
            self.save()
            with self.assertRaises(ValueError):
                verify_bank(self.root, REPO, self.emit)

    def test_changed_binary_or_symbols_reject(self):
        for suffix in ['key', 'frag.cg', 'frag.gxp', 'frag.sdb']:
            path = self.root / ('combiner_0000.' + suffix)
            data = path.read_bytes()
            path.write_bytes(b'changed')
            with self.assertRaises(ValueError):
                verify_bank(self.root, REPO, self.emit)
            path.write_bytes(data)

    @unittest.skipUnless(TOOL, 'requires the actual host emitter')
    def test_source_generation_in_place_preserves_all_input_keys(self):
        # The first canonical output overlaps the second sorted input. Reading
        # the complete input set first prevents overwriting an unread material.
        other = list(struct.unpack('<42I', self.key))
        other[41] = 0
        other = struct.pack('<42I', *other)
        (self.root / 'a.key').write_bytes(self.key)
        (self.root / 'combiner_0000.key').write_bytes(other)
        generate_sources(self.root, REPO, TOOL, self.root)
        identity = json.loads((self.root / 'source_identity.json').read_text())
        actual = {(self.root / (item['name'] + '.key')).read_bytes() for item in identity['shaders']}
        self.assertEqual(actual, {self.key, other})
        emit = tool_emitter(TOOL)
        for item in identity['shaders']:
            name = item['name']
            self.assertEqual(emit((self.root / (name + '.key')).read_bytes()),
                             (self.root / (name + '.frag.cg')).read_bytes())


if __name__ == '__main__':
    unittest.main()
