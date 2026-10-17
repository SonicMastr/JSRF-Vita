"""Unit tests for tools/shaderseed (synthetic programs and identities only; no game data)."""
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import unittest

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE))
import seedlib  # noqa: E402

ARCHIVE = "e0b9f4a514f1185a50df9764bea33f44669cb7bb0761162b1d0a4463fbbfc6da"


def gxp(parameters, stamp=(0x00, 0x3A90)):
    """A minimal GXP: the 156-byte header, the parameter table right after it, then the names.
    `parameters` holds (name, category, components, array size, resource index)."""
    table = seedlib.GXP_HEADER_BYTES
    names_at = table + seedlib.PARAMETER_BYTES * len(parameters)
    names = b"".join(p[0] + b"\0" for p in parameters)
    size = names_at + len(names)
    header = bytearray(seedlib.GXP_HEADER_BYTES)
    header[0:4] = b"GXP\0"
    header[6] = stamp[0]
    struct.pack_into("<I", header, 8, size)
    struct.pack_into("<II", header, 36, len(parameters), table - 40)
    struct.pack_into("<H", header, 108, stamp[1])
    body = bytearray()
    name_offset = names_at
    for index, (name, category, components, array_size, resource) in enumerate(parameters):
        at = table + index * seedlib.PARAMETER_BYTES
        body += struct.pack("<iHBBIi", name_offset - at, category | components << 8, 0, 0, array_size, resource)
        name_offset += len(name) + 1
    return bytes(header) + bytes(body) + names


def pair(attributes=(b"in_position", b"in_uv0"), strict=False):
    vertex = b"#version 100\nuniform mat4 world;\nuniform highp mat4 view;\nattribute vec4 in_position;\n"
    return seedlib.Pair(vertex, b"#version 100\nvoid main() {}\n", attributes, strict)


class Hashing(unittest.TestCase):
    def test_fnv1a64_matches_the_rfc_vectors(self):
        self.assertEqual(seedlib.fnv1a64(b""), 0xCBF29CE484222325)
        self.assertEqual(seedlib.fnv1a64(b"a"), 0xAF63DC4C8601EC8C)
        self.assertEqual(seedlib.fnv1a64(b"foo", b"bar"), 0x85944171F73967E8)

    def test_key_is_driver_nul_identity(self):
        self.assertEqual(seedlib.cache_key(b"d", b"i"), "%016x" % seedlib.fnv1a64(b"d\0i"))
        self.assertNotEqual(seedlib.cache_key(b"d", b"i"), seedlib.cache_key(b"di", b""))

    def test_driver_string_is_the_default_namespace(self):
        self.assertEqual(seedlib.driver_string(ARCHIVE),
                         ("vitaGL program format v1 %s shark O1 fastmath=1 fastprecision=0 fastint=1" % ARCHIVE).encode())
        self.assertTrue(seedlib.driver_string(ARCHIVE, tag="seed:x").endswith(b"fastint=1 seed:x"))
        with self.assertRaises(ValueError):
            seedlib.driver_string("E0B9")


class Identities(unittest.TestCase):
    def test_identity_round_trips(self):
        for strict in (False, True):
            identity = pair(strict=strict).identity()
            parsed = seedlib.parse_identity(identity)
            self.assertEqual(parsed.identity(), identity)
            self.assertEqual(parsed.strict, strict)
            self.assertEqual(parsed.attributes, [b"in_position", b"in_uv0"])

    def test_identity_layout_is_shader_plan_identity(self):
        identity = seedlib.Pair(b"V", b"FF", [b"a"], True).identity()
        self.assertEqual(identity, b"JSRF GLES2 program v2 pair semantics\nbindings\n"
                                   b"strict NV2A vertex fastmath=0 fastprecision=0\n0 a\nvertex 1\nVfragment 2\nFF")

    def test_noncanonical_identities_are_refused(self):
        identity = pair().identity()
        for bad in (identity + b"x", identity[:-1], identity.replace(b"v2 pair", b"v1 pair"),
                    identity.replace(b"1 in_uv0", b"2 in_uv0")):
            with self.assertRaises(ValueError):
                seedlib.parse_identity(bad)

    def test_plan_payload_decodes(self):
        p = pair(strict=True)
        payload = struct.pack("<II", 1, 2)
        for string in (*p.attributes, p.vertex, p.fragment):
            payload += struct.pack("<I", len(string)) + string
        self.assertEqual(seedlib.decode_plan(payload).identity(), p.identity())


class Records(unittest.TestCase):
    def test_record_round_trip_and_checksum(self):
        record = seedlib.encode_record(b"drv", b"ident", b"\x01\x02")
        self.assertEqual(record[:8], b"JSRFPB01")
        self.assertEqual(seedlib.decode_record(record), (b"drv", b"ident", b"\x01\x02"))
        with self.assertRaises(ValueError):
            seedlib.decode_record(record[:-1] + b"\x03")
        with self.assertRaises(ValueError):
            seedlib.decode_record(record + b"\0")

    def test_binary_round_trip(self):
        vertex = gxp([(b"in_position", 0, 4, 1, 0)])
        fragment = gxp([])
        registers = [0] + [seedlib.UNBOUND_REGISTER] * 15
        binary = seedlib.assemble_binary(1, registers, ([], vertex), ([], fragment))
        self.assertEqual(len(binary), 132 + 8 + len(vertex) + 8 + len(fragment))
        self.assertEqual(seedlib.split_binary(binary), (1, registers, [([], vertex), ([], fragment)]))
        with self.assertRaises(ValueError):
            seedlib.split_binary(binary + b"\0")


class Serializer(unittest.TestCase):
    def test_default_bindings_then_ordered_binds(self):
        # Parameters in table order: in_uv0 (register 4), in_position (0). Defaults give slot 0 -> 4, slot 1 -> 0;
        # binding in_position to 0 swaps them back; in_normal is not in the program; in_uv0 bound to 2 moves register
        # 4 out of slot 1, which takes slot 2's unbound marker.
        program = gxp([(b"in_uv0", 0, 4, 1, 4), (b"in_position", 0, 4, 1, 0), (b"world", 1, 4, 4, 0)])
        highest, registers = seedlib.attribute_registers(program, [b"in_position", b"in_normal", b"in_uv0"])
        self.assertEqual(highest, 3)
        self.assertEqual(registers[:4], [0, seedlib.UNBOUND_REGISTER, 4, seedlib.UNBOUND_REGISTER])

    def test_unbound_attributes_keep_their_default_slots(self):
        # set_default_attrib_binding runs at glAttachShader, before any glBindAttribLocation: an attribute the
        # bindings never name keeps the slot its table position gave it.
        program = gxp([(b"in_position", 0, 4, 1, 0), (b"in_extra", 0, 4, 1, 8)])
        highest, registers = seedlib.attribute_registers(program, [b"in_position"])
        self.assertEqual((highest, registers[:3]), (2, [0, 8, seedlib.UNBOUND_REGISTER]))

    def test_absent_bindings_leave_unbound_slots(self):
        program = gxp([(b"in_position", 0, 4, 1, 0), (b"in_uv0", 0, 4, 1, 4)])
        highest, registers = seedlib.attribute_registers(program, [b"in_position", b"a", b"b", b"c", b"in_uv0"])
        self.assertEqual((highest, registers[:5]), (5, [0, 0xDEAD, 0xDEAD, 0xDEAD, 4]))

    def test_matrix_indices_follow_the_parameter_table(self):
        program = gxp([(b"in_position", 0, 4, 1, 0), (b"world", 1, 4, 4, 0), (b"view", 1, 4, 4, 16)])
        names = seedlib.glsl_matrix_uniforms(pair().vertex)
        self.assertEqual(names, [b"world", b"view"])
        self.assertEqual(seedlib.matrix_indices(program, names), [1, 2])
        with self.assertRaises(ValueError):
            seedlib.matrix_indices(program, [b"view", b"world"])
        with self.assertRaises(ValueError):
            seedlib.matrix_indices(program, [b"absent"])

    def test_compiler_stamp(self):
        device, pc = gxp([], (0x00, 0x3A90)), gxp([], (0x50, 0x3DC0))
        self.assertEqual(seedlib.compiler_stamp(device), seedlib.DEVICE_COMPILER_STAMP)
        self.assertNotEqual(device, pc)
        self.assertEqual(seedlib.without_compiler_stamp(device), seedlib.without_compiler_stamp(pc))


class Optimization(unittest.TestCase):
    def test_same_interface_passes(self):
        o1 = gxp([(b"lod_bias", 1, 4, 1, 0), (b"stage_texture0", 2, 0, 1, 0)])
        o3 = o1[:156] + o1[156:]   # an equal program: only the interface is compared
        self.assertEqual(seedlib.interface_differences(o1, o3), [])

    def test_changed_parameters_flags_or_varyings_are_reported(self):
        o1 = gxp([(b"lod_bias", 1, 4, 1, 0), (b"stage_texture0", 2, 0, 1, 0)])
        self.assertIn("parameter", " ".join(seedlib.interface_differences(
            o1, gxp([(b"lod_bias", 1, 4, 1, 4), (b"stage_texture0", 2, 0, 1, 0)]))))
        self.assertIn("parameter", " ".join(seedlib.interface_differences(o1, gxp([(b"lod_bias", 1, 4, 1, 0)]))))
        flags = bytearray(o1)
        flags[20] ^= 2
        self.assertIn("program flags", " ".join(seedlib.interface_differences(o1, bytes(flags))))


class Reuse(unittest.TestCase):
    def setUp(self):
        sys.path.insert(0, str(HERE))
        import shaderseed
        self.shaderseed = shaderseed

    def record(self, archive, stamp=seedlib.DEVICE_COMPILER_STAMP, registers=None):
        p = pair()
        program = gxp([(b"in_position", 0, 4, 1, 0), (b"world", 1, 4, 4, 0), (b"view", 1, 4, 4, 16)], stamp)
        prefix = registers or seedlib.attribute_registers(program, p.attributes)
        binary = seedlib.assemble_binary(*prefix, ([1, 2], program), ([], gxp([], stamp)))
        return seedlib.encode_record(seedlib.driver_string(archive), p.identity(), binary), binary

    def test_device_records_are_reused_and_own_outputs_ignored(self):
        other = "1" * 64
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            (root / "device").mkdir()
            (root / "own").mkdir()
            record, binary = self.record(other)
            (root / "device" / "a.bin").write_bytes(record)
            # A different binary in the excluded folder would make the device records disagree.
            (root / "own" / "b.bin").write_bytes(self.record(other, registers=(1, [8] + [0xDEAD] * 15))[0])
            runtime = self.shaderseed.Runtime([root], {other}, seedlib.compiler_identity(), {(root / "own").resolve()})
            self.assertEqual(runtime.binary_for(pair().identity(), pair()), (binary, ["11111111"]))
            runtime = self.shaderseed.Runtime([root], {other}, seedlib.compiler_identity(), set())
            self.assertEqual(runtime.binary_for(pair().identity(), pair()), (None, "device records disagree"))
            # A folder prepare wrote (its marker) never vouches for a record, in this run or a later one.
            (root / "own" / self.shaderseed.SEED_MARKER).write_text("")
            runtime = self.shaderseed.Runtime([root], {other}, seedlib.compiler_identity(), set())
            self.assertEqual(runtime.binary_for(pair().identity(), pair()), (binary, ["11111111"]))
            # Archives not named, and programs the device's compiler did not write, are not reused.
            runtime = self.shaderseed.Runtime([root / "device"], {"2" * 64}, seedlib.compiler_identity(), set())
            self.assertEqual(runtime.binary_for(pair().identity(), pair()), (None, "no device record"))
            (root / "device" / "a.bin").write_bytes(self.record(other, stamp=(0x50, 0x3DC0))[0])
            runtime = self.shaderseed.Runtime([root / "device"], {other}, seedlib.compiler_identity(), set())
            self.assertEqual(runtime.binary_for(pair().identity(), pair())[1], "not the device compiler's output")


class Tool(unittest.TestCase):
    def run_tool(self, *args):
        return subprocess.run([sys.executable, "-I", str(HERE / "shaderseed.py"), *args], capture_output=True, text=True)

    def test_collect_and_check(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            sources, identities, seed = root / "sources", root / "identities", root / "seed"
            sources.mkdir()
            seed.mkdir()
            p = pair()
            (sources / "a.identity").write_bytes(p.identity())
            (sources / "old.bin").write_bytes(seedlib.encode_record(b"other driver", p.identity(), b"\x01"))
            (sources / "junk.identity").write_bytes(b"JSRF GLES2 program v1\n")
            result = self.run_tool("collect", "--out", str(identities), str(sources))
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertEqual([f.name for f in identities.iterdir()], [seedlib.identity_file_name(p.identity())])
            driver = seedlib.driver_string(ARCHIVE)
            program = gxp([(b"in_position", 0, 4, 1, 0), (b"world", 1, 4, 4, 0), (b"view", 1, 4, 4, 16)])
            binary = seedlib.assemble_binary(*seedlib.attribute_registers(program, p.attributes), ([1, 2], program),
                                             ([], gxp([])))
            key = seedlib.cache_key(driver, p.identity())
            (seed / (key + ".bin")).write_bytes(seedlib.encode_record(driver, p.identity(), binary))
            result = self.run_tool("check", "--seed", str(seed), "--archive-sha256", ARCHIVE)
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            # The same record under another name, or for another driver, fails.
            (seed / (key + ".bin")).rename(seed / "0000000000000000.bin")
            self.assertEqual(self.run_tool("check", "--seed", str(seed), "--archive-sha256", ARCHIVE).returncode, 1)
            (seed / "0000000000000000.bin").rename(seed / (key + ".bin"))
            self.assertEqual(self.run_tool("check", "--seed", str(seed), "--archive-sha256", "0" * 64).returncode, 1)

    def test_compare_reports_identical_and_stamp_only_differences(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            seed, fetched = root / "seed", root / "fetched"
            seed.mkdir()
            fetched.mkdir()
            driver, identity = seedlib.driver_string(ARCHIVE), pair().identity()
            def record(stamp):
                return seedlib.encode_record(driver, identity, seedlib.assemble_binary(
                    0, [seedlib.UNBOUND_REGISTER] * 16, ([], gxp([], stamp)), ([], gxp([], stamp))))
            (seed / "a.bin").write_bytes(record((0x50, 0x3DC0)))
            (fetched / "a.bin").write_bytes(record((0x50, 0x3DC0)))
            result = self.run_tool("compare", "--seed", str(seed), "--fetched", str(fetched))
            self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            self.assertIn("byte-identical", result.stdout)
            (fetched / "a.bin").write_bytes(record((0x00, 0x3A90)))
            result = self.run_tool("compare", "--seed", str(seed), "--fetched", str(fetched))
            self.assertEqual(result.returncode, 1)
            self.assertIn('"gxp": false, "gxp_without_stamps": true', result.stdout)

    def test_optimized_fragments_need_a_tag(self):
        with tempfile.TemporaryDirectory() as temporary:
            root = Path(temporary)
            (root / "ids").mkdir()
            common = ["prepare", "--identities", str(root / "ids"), "--archive-sha256", ARCHIVE, "--out",
                      str(root / "seed"), "--work", str(root / "work"), "--translator", sys.executable,
                      "--psp2cgc", sys.executable, "--fragment-optimization", "3"]
            result = self.run_tool(*common)
            self.assertNotEqual(result.returncode, 0)
            self.assertIn("needs a --tag", result.stderr)
            self.assertEqual(self.run_tool(*common, "--tag", "offlineFragment=qualifiedO3-runtimeO1").returncode, 0)

    def test_outputs_inside_the_repository_are_refused(self):
        result = self.run_tool("collect", "--out", str(HERE / "never"), str(HERE))
        self.assertNotEqual(result.returncode, 0)
        self.assertFalse((HERE / "never").exists())


if __name__ == "__main__":
    unittest.main()
