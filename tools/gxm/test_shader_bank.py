import hashlib
import json
from pathlib import Path
import tempfile
import unittest

from verify_shader_bank import SHADERS, verify_bank


class ShaderBankTests(unittest.TestCase):
    def test_native_bank_requires_full_combiner_pair(self):
        self.assertTrue({'combiner.vert', 'combiner.frag'}.issubset(SHADERS))
        self.assertIn('fixed_function.vert', SHADERS)
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.sources = self.root / "sources"
        self.sources.mkdir()
        shared = self.sources / 'sampling.cginc'
        shared.write_bytes(b'synthetic shared sampling')
        self.records = []
        for name in sorted(SHADERS):
            source = self.sources / (name + ".cg")
            binary = self.root / (name + ".gxp")
            symbols = self.root / (name + ".sdb")
            source.write_bytes(("synthetic " + name).encode())
            binary.write_bytes(b"synthetic binary " + name.encode())
            symbols.write_bytes(b"synthetic symbols " + name.encode())
            stage = name.rsplit(".", 1)[1]
            self.records.append({"shader": name, "stage": stage,
                "profile": "sce_vp_psp2" if stage == "vert" else "sce_fp_psp2",
                "arguments": ["-O2" if name == 'combiner.frag' else "-O1", "-nofastmath", "-bestprecision", "-nofastint", "-Werror"],
                "source_sha256": hashlib.sha256(source.read_bytes()).hexdigest(),
                "gxp_sha256": hashlib.sha256(binary.read_bytes()).hexdigest(),
                "sdb_sha256": hashlib.sha256(symbols.read_bytes()).hexdigest()})
        self.manifest = {"schema": 1, "compiler_version": "synthetic compiler",
            "compiler_sha256": "a" * 64, "shaders": self.records,
            "sampling_sha256": hashlib.sha256(shared.read_bytes()).hexdigest()}
        self.save()

    def save(self):
        (self.root / "identity.json").write_text(json.dumps(self.manifest), encoding="utf-8")

    def test_matching_bank(self):
        verify_bank(self.root, self.sources)

    def test_full_combiner_requires_qualified_o2_without_relaxing_precision(self):
        record = next(record for record in self.records if record['shader'] == 'combiner.frag')
        record['arguments'] = ['-O2', '-nofastmath', '-bestprecision', '-nofastint', '-Werror']
        self.save()
        verify_bank(self.root, self.sources)
        for rejected in (
                ['-O1', '-nofastmath', '-bestprecision', '-nofastint', '-Werror'],
                ['-O2', '-nofastmath', '-nofastint', '-Werror'],
                ['-O3', '-nofastmath', '-bestprecision', '-nofastint', '-Werror']):
            with self.subTest(arguments=rejected):
                record['arguments'] = rejected
                self.save()
                with self.assertRaisesRegex(ValueError, 'compiler profile'):
                    verify_bank(self.root, self.sources)

    def test_other_programs_reject_unqualified_o2(self):
        for record in self.records:
            if record['shader'] == 'combiner.frag':
                continue
            with self.subTest(shader=record['shader']):
                record['arguments'][0] = '-O2'
                self.save()
                with self.assertRaisesRegex(ValueError, 'compiler profile'):
                    verify_bank(self.root, self.sources)
                record['arguments'][0] = '-O1'

    def test_changed_source_rejects_stale_gxp(self):
        (self.sources / "present.vert.cg").write_bytes(b"changed source")
        with self.assertRaisesRegex(ValueError, "source digest"):
            verify_bank(self.root, self.sources)

    def test_changed_shared_sampling_source_rejects_stale_gxp(self):
        shared = self.sources / 'sampling.cginc'
        shared.write_bytes(b'synthetic shared sampling')
        self.manifest['sampling_sha256'] = hashlib.sha256(shared.read_bytes()).hexdigest()
        self.save()
        verify_bank(self.root, self.sources)
        shared.write_bytes(b'changed shared sampling')
        with self.assertRaisesRegex(ValueError, 'sampling digest'):
            verify_bank(self.root, self.sources)

    def test_changed_binary_or_symbols_reject(self):
        for suffix, message in (("gxp", "GXP digest"), ("sdb", "SDB digest")):
            with self.subTest(suffix=suffix):
                path = self.root / ("diagnostic.frag." + suffix)
                old = path.read_bytes()
                path.write_bytes(b"changed")
                with self.assertRaisesRegex(ValueError, message):
                    verify_bank(self.root, self.sources)
                path.write_bytes(old)

    def test_duplicate_missing_or_unknown_variants_reject(self):
        for records in (self.records[:-1], self.records + [self.records[0]],
                        [dict(self.records[0], shader="unknown.vert")] + self.records[1:]):
            with self.subTest(records=len(records)):
                self.manifest["shaders"] = records
                self.save()
                with self.assertRaises(ValueError):
                    verify_bank(self.root, self.sources)

    def test_relaxed_compiler_profile_rejects(self):
        self.records[0]["arguments"] = ["-O4", "-fastprecision"]
        self.save()
        with self.assertRaisesRegex(ValueError, "compiler profile"):
            verify_bank(self.root, self.sources)

    def test_malformed_identity_rejects(self):
        for identity in ([], {"schema": True}, dict(self.manifest, compiler_sha256="invalid"),
                         dict(self.manifest, shaders=[None])):
            with self.subTest(identity=identity):
                self.manifest = identity
                self.save()
                with self.assertRaises(ValueError):
                    verify_bank(self.root, self.sources)


if __name__ == "__main__":
    unittest.main()
