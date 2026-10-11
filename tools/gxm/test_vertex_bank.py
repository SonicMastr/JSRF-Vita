import hashlib
import json
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest

from vertex_bank import ARGUMENTS, embed_bank, emitter_digest, verify_bank

REPO = Path(__file__).resolve().parents[2]
TOOL = None
if '--tool' in sys.argv:
    index = sys.argv.index('--tool')
    TOOL = Path(sys.argv[index+1])
    del sys.argv[index:index+2]


class VertexBankTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        # Synthetic single END NOP, not game-derived microcode.
        self.words = struct.pack('<5I', 0x00012078, 0, 0, 0, 1)
        self.source = b'synthetic current emitted source\n'
        for suffix, data in [('words', self.words), ('vert.cg', self.source),
                             ('vert.gxp', b'compiled synthetic GXP'), ('vert.sdb', b'synthetic symbols')]:
            (self.root / ('vertex_0000.' + suffix)).write_bytes(data)
        self.record = {'name': 'vertex_0000', 'word_count': 5,
            'words_sha256': hashlib.sha256(self.words).hexdigest(),
            'source_sha256': hashlib.sha256(self.source).hexdigest(),
            'gxp_sha256': hashlib.sha256(b'compiled synthetic GXP').hexdigest(),
            'sdb_sha256': hashlib.sha256(b'synthetic symbols').hexdigest()}
        self.manifest = {'schema': 1, 'kind': 'nv2a-gxm-vertices',
            'compiler_version': 'synthetic compiler', 'compiler_sha256': 'a' * 64,
            'generator_sha256': 'b' * 64, 'emitter_sha256': emitter_digest(REPO),
            'arguments': ARGUMENTS, 'profile': 'sce_vp_psp2', 'shaders': [self.record]}
        self.save()

    def save(self):
        (self.root / 'identity.json').write_text(json.dumps(self.manifest), encoding='utf-8')

    def emit(self, words):
        # Model a changed instruction producing different source. Integration
        # tests invoke the actual C++ emitter; no SDK compiler is needed here.
        return self.source if words == self.words else b'different semantics\n'

    def test_verified_bank_embeds_exact_aligned_bytes(self):
        records = verify_bank(self.root, REPO, self.emit)
        output = self.root / 'bank.cpp'
        embed_bank(records, output)
        text = output.read_text(encoding='utf-8')
        self.assertIn('alignas(16)', text)
        self.assertIn('0x00012078u', text)
        self.assertIn('GxmVertexBank compiled_gxm_vertex_bank()', text)

    def test_changed_words_and_resigned_digest_still_reject_stale_source(self):
        changed = struct.pack('<5I', 0x00012078, 0, 1, 0, 1)
        (self.root / 'vertex_0000.words').write_bytes(changed)
        self.record['words_sha256'] = hashlib.sha256(changed).hexdigest()
        self.save()
        with self.assertRaisesRegex(ValueError, 'current emitter'):
            verify_bank(self.root, REPO, self.emit)

    def test_resigned_changed_source_rejects(self):
        changed = b'edited source with a new digest'
        (self.root / 'vertex_0000.vert.cg').write_bytes(changed)
        self.record['source_sha256'] = hashlib.sha256(changed).hexdigest()
        self.save()
        with self.assertRaisesRegex(ValueError, 'current emitter'):
            verify_bank(self.root, REPO, self.emit)

    def test_missing_changed_binary_or_symbols_reject(self):
        for suffix in ['words', 'vert.cg', 'vert.gxp', 'vert.sdb']:
            with self.subTest(suffix=suffix):
                path = self.root / ('vertex_0000.' + suffix)
                old = path.read_bytes()
                path.write_bytes(b'changed')
                with self.assertRaises(ValueError):
                    verify_bank(self.root, REPO, self.emit)
                path.unlink()
                with self.assertRaises(ValueError):
                    verify_bank(self.root, REPO, self.emit)
                path.write_bytes(old)

    def test_stale_emitter_relaxed_flags_and_missing_identity_reject(self):
        for field, value in [('emitter_sha256', '0' * 64), ('arguments', ['-O4']),
                             ('profile', 'sce_fp_psp2'), ('compiler_sha256', None),
                             ('generator_sha256', None), ('schema', True)]:
            with self.subTest(field=field):
                old = self.manifest[field]
                self.manifest[field] = value
                self.save()
                with self.assertRaises(ValueError):
                    verify_bank(self.root, REPO, self.emit)
                self.manifest[field] = old

    def test_duplicate_empty_and_path_traversal_reject(self):
        for records in [[], [self.record, self.record], [dict(self.record, name='../vertex')]]:
            self.manifest['shaders'] = records
            self.save()
            with self.assertRaises(ValueError):
                verify_bank(self.root, REPO, self.emit)

    def test_full_header_length_required(self):
        for words in [b'', self.words[:-1], self.words + bytes(4),
                      struct.pack('<5I', 0x00012079, 0, 0, 0, 1)]:
            (self.root / 'vertex_0000.words').write_bytes(words)
            self.record['words_sha256'] = hashlib.sha256(words).hexdigest()
            self.save()
            with self.assertRaisesRegex(ValueError, 'microcode'):
                verify_bank(self.root, REPO, self.emit)

    @unittest.skipUnless(TOOL, 'integration requires host gxm_vertex_generator')
    def test_real_generator_deduplicates_complete_words_and_rejects_bad_input(self):
        from vertex_bank import generate_sources, tool_emitter
        # Valid END NOP with canonical unused source fields (facts section 3).
        code = struct.pack('<5I', 0x00012078, 0, 0x1b, 0x0836106c, 0x10000ff9)
        # A word after END is retained in exact identity despite identical IR.
        trailing = struct.pack('<I', 0x00022078) + code[4:] + bytes(16)
        xbe = self.root/'synthetic.xbe'
        xbe.write_bytes(b'XBEH'+code+code+trailing)
        directory = self.root/'generated'
        generate_sources(directory, REPO, TOOL, xbe)
        identity = json.loads((directory/'source_identity.json').read_text())
        self.assertEqual(len(identity['shaders']), 2)
        emitted = tool_emitter(TOOL)
        self.assertEqual(emitted(code), emitted(trailing))
        for record in identity['shaders']:
            name = record['name']
            self.assertEqual(emitted((directory/(name+'.words')).read_bytes()),
                             (directory/(name+'.vert.cg')).read_bytes())
            for suffix, field in [('vert.gxp','gxp_sha256'), ('vert.sdb','sdb_sha256')]:
                value = ('synthetic '+suffix).encode()
                (directory/(name+'.'+suffix)).write_bytes(value)
                record[field] = hashlib.sha256(value).hexdigest()
        identity.update(compiler_version='synthetic compiler', compiler_sha256='a'*64,
                        arguments=ARGUMENTS, profile='sce_vp_psp2')
        (directory/'identity.json').write_text(json.dumps(identity))
        self.assertEqual(len(verify_bank(directory,REPO,emitted)),2)
        edited = emitted(code)+b'// re-signed edited source\n'
        (directory/'vertex_0000.vert.cg').write_bytes(edited)
        identity['shaders'][0]['source_sha256'] = hashlib.sha256(edited).hexdigest()
        (directory/'identity.json').write_text(json.dumps(identity))
        with self.assertRaisesRegex(ValueError,'current emitter'):
            verify_bank(directory,REPO,emitted)
        (self.root/'invalid.words').write_bytes(code+bytes(4))
        run = subprocess.run([str(TOOL),'--emit',str(self.root/'invalid.words'),
                              str(self.root/'invalid.cg')],capture_output=True)
        self.assertNotEqual(run.returncode,0)
        self.assertFalse((self.root/'invalid.cg').exists())
        xbe.write_bytes(b'not an XBE')
        with self.assertRaises(subprocess.CalledProcessError):
            generate_sources(directory,REPO,TOOL,xbe)
        self.assertFalse((directory/'source_identity.json').exists())
        self.assertFalse((directory/'identity.json').exists())


if __name__ == '__main__':
    unittest.main()
