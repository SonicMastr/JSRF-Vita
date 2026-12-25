#!/usr/bin/env python3
"""build/package.py: the package's files, its param.sfo, its shader bank and its pictures. Run in WSL with VitaSDK (vita-mksfoex,
vita-pack-vpk):

    python3 jet2/port/tests/build/test_package.py
"""
import struct
import sys
import tempfile
import unittest
import zipfile
import zlib
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / 'build'))
import config  # noqa: E402
import package  # noqa: E402

PORT = Path(__file__).resolve().parents[2]
OURS = config.livearea_of({})
SDK = Path('/usr/local/vitasdk')
SOME_BANK = b'JET2GXMB' + bytes(range(256)) * 20


def sfo_values(data):
    """A param.sfo's keys and values. Its head: magic, version, where the keys and the values start, how many."""
    magic, _, keys, values, count = struct.unpack_from('<4sIIII', data)
    assert magic == b'\0PSF'
    found = {}
    for i in range(count):
        key, form, used, _, at = struct.unpack_from('<HHIII', data, 20 + i * 16)
        name = data[keys + key:data.index(b'\0', keys + key)].decode()
        value = data[values + at:values + at + used]
        found[name] = struct.unpack('<I', value)[0] if form == 0x0404 else value.rstrip(b'\0').decode()
    return found


def picture(data):
    """Width, height, bit depth and colour type of a PNG whose chunks and length are right."""
    assert data[:8] == b'\x89PNG\r\n\x1a\n'
    at, body, head = 8, b'', None
    while at < len(data):
        size, kind = struct.unpack_from('>I4s', data, at)
        content = data[at + 8:at + 8 + size]
        assert struct.unpack_from('>I', data, at + 8 + size)[0] == zlib.crc32(kind + content)
        if kind == b'IHDR':
            head = struct.unpack('>IIBB', content[:10])
        if kind == b'IDAT':
            body += content
        at += 12 + size
    assert len(zlib.decompress(body)) == (head[0] + 1) * head[1]
    return head


class Package(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.folder = tempfile.TemporaryDirectory()
        out = Path(cls.folder.name)
        (out / 'eboot.bin').write_bytes(b'the program')
        (out / 'my bank').write_bytes(SOME_BANK)
        cls.vpk = zipfile.ZipFile(package.make(SDK, out / 'eboot.bin', out / 'my bank', out / 'JSRF-Vita.vpk', OURS))

    @classmethod
    def tearDownClass(cls):
        cls.vpk.close()
        cls.folder.cleanup()

    def test_holds_the_program_its_bank_and_its_system_files_only(self):
        files = {name for name in self.vpk.namelist() if not name.endswith('/')}
        self.assertEqual(files, {'eboot.bin', 'bank.jet2gxm', 'sce_sys/param.sfo', 'sce_sys/icon0.png',
                                 'sce_sys/pic0.png', 'sce_sys/livearea/contents/bg0.png', 'sce_sys/livearea/contents/startup.png',
                                 'sce_sys/livearea/contents/template.xml'})
        self.assertEqual(self.vpk.read('eboot.bin'), b'the program')
        self.assertEqual(self.vpk.read('bank.jet2gxm'), SOME_BANK)

    def test_the_port_reads_the_bank_where_the_package_has_it(self):
        self.assertIn(f'"app0:{package.BANK}"', (PORT / 'gxm' / 'bank_place.h').read_text())

    def test_asks_for_the_large_memory_mode(self):
        values = sfo_values(self.vpk.read('sce_sys/param.sfo'))
        self.assertEqual(values['ATTRIBUTE2'], 12)
        self.assertEqual(values['TITLE'], 'Jet Set Radio Future')
        self.assertEqual(values['TITLE_ID'], 'JSRF00001')
        self.assertRegex(values['APP_VER'], r'^\d\d\.\d\d$')

    def test_the_pictures_have_the_sizes_the_vita_takes(self):
        for name, size in (('sce_sys/icon0.png', (128, 128)), ('sce_sys/pic0.png', (960, 544)),
                           ('sce_sys/livearea/contents/bg0.png', (840, 500)),
                           ('sce_sys/livearea/contents/startup.png', (280, 158))):
            with self.subTest(name):
                self.assertEqual(picture(self.vpk.read(name)), (*size, 8, 3))


class PackageOfABuild(unittest.TestCase):
    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.out = Path(folder.name)
        self.program = self.out / 'eboot.bin'
        self.program.write_bytes(b'the program')

    def test_a_build_with_a_bank_makes_the_package_and_puts_the_bank_beside_the_program(self):
        bank = self.out / 'elsewhere'
        bank.write_bytes(SOME_BANK)
        self.assertIn('JSRF-Vita.vpk', package.of_build(SDK, self.program, bank, OURS))
        self.assertEqual((self.out / 'bank.jet2gxm').read_bytes(), SOME_BANK)
        self.assertEqual(zipfile.ZipFile(self.out / 'JSRF-Vita.vpk').read('bank.jet2gxm'), SOME_BANK)

    def test_a_build_without_a_bank_makes_no_package_and_leaves_no_older_one(self):
        for name in ('JSRF-Vita.vpk', 'bank.jet2gxm'):
            (self.out / name).write_bytes(b'of an earlier build')
        self.assertIn('JET2_SHADER_BANK', package.of_build(SDK, self.program, None, OURS))
        self.assertEqual([path.name for path in self.out.iterdir()], ['eboot.bin'])


class PicturesOfTheBuilder(unittest.TestCase):
    """JET2_LIVEAREA: a folder with a sce_sys folder of one's own icon, start-up picture and LiveArea."""

    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.out = Path(folder.name).resolve()
        self.art = self.out / 'art'
        contents = self.art / 'sce_sys' / 'livearea' / 'contents'
        contents.mkdir(parents=True)
        (self.art / 'sce_sys' / 'icon0.png').write_bytes(b'my icon')
        (self.art / 'sce_sys' / 'pic0.png').write_bytes(b'my start-up picture')
        (self.art / 'sce_sys' / 'param.sfo').write_bytes(b'of another package')
        (contents / 'bg0.png').write_bytes(b'my background')
        self.template = contents / 'template.xml'
        self.template.write_text('<livearea style="a1" format-ver="01.00" content-rev="1"></livearea>')

    def given(self):
        return config.livearea_of({'JET2_LIVEAREA': str(self.art)})

    def test_they_take_the_place_of_the_repositorys(self):
        for name in ('eboot.bin', 'bank'):
            (self.out / name).write_bytes(SOME_BANK)
        with zipfile.ZipFile(package.make(SDK, self.out / 'eboot.bin', self.out / 'bank', self.out / 'JSRF-Vita.vpk',
                                          self.given())) as vpk:
            files = {name for name in vpk.namelist() if not name.endswith('/')}
            self.assertEqual(sfo_values(vpk.read('sce_sys/param.sfo'))['TITLE'], 'Jet Set Radio Future')
            self.assertEqual(files, {'eboot.bin', 'bank.jet2gxm', 'sce_sys/param.sfo', 'sce_sys/icon0.png',
                                     'sce_sys/pic0.png', 'sce_sys/livearea/contents/bg0.png',
                                     'sce_sys/livearea/contents/template.xml'})
            self.assertEqual(len(vpk.namelist()), len(set(vpk.namelist())))
            self.assertEqual(vpk.read('sce_sys/icon0.png'), b'my icon')
            self.assertEqual(vpk.read('sce_sys/livearea/contents/template.xml'), self.template.read_bytes())

    def test_no_variable_is_the_repositorys(self):
        self.assertEqual(config.livearea_of({}), PORT.parents[1] / 'livearea')
        self.assertEqual(config.livearea_of({'JET2_LIVEAREA': ''}), PORT.parents[1] / 'livearea')

    def test_a_build_from_a_copy_of_the_sources_has_the_repositorys(self):
        script = (PORT.parents[1] / 'scripts' / 'jet2_port_build.sh').read_text()
        self.assertIn('"$repo" "$mirror/port" jet2/port livearea\n', script)

    def test_a_folder_without_an_icon_or_a_template_stops_the_build(self):
        for name in ('icon0.png', 'livearea/contents/template.xml'):
            path = self.art / 'sce_sys' / name
            kept = path.read_bytes()
            path.unlink()
            with self.subTest(name), self.assertRaises(SystemExit) as stopped:
                self.given()
            self.assertIn(name, str(stopped.exception))
            path.write_bytes(kept)

    def test_a_style_the_vita_does_not_have_stops_the_build(self):
        self.template.write_text('<livearea style="ad0" format-ver="01.00" content-rev="1"></livearea>')
        with self.assertRaises(SystemExit) as stopped:
            self.given()
        self.assertIn('ad0', str(stopped.exception))


class ShaderBankOfTheBuild(unittest.TestCase):
    """JET2_SHADER_BANK (build/config.py)."""

    def setUp(self):
        folder = tempfile.TemporaryDirectory()
        self.addCleanup(folder.cleanup)
        self.path = Path(folder.name, 'some.jet2gxm').resolve()

    def test_no_variable_is_no_bank(self):
        self.assertIsNone(config.shader_bank_of({}))
        self.assertIsNone(config.shader_bank_of({'JET2_SHADER_BANK': ''}))

    def test_a_bank_outside_the_repository_is_taken(self):
        self.path.write_bytes(SOME_BANK)
        self.assertEqual(config.shader_bank_of({'JET2_SHADER_BANK': str(self.path)}), self.path)

    def test_a_missing_file_and_one_that_is_no_bank_stop_the_build(self):
        with self.assertRaises(SystemExit):
            config.shader_bank_of({'JET2_SHADER_BANK': str(self.path)})
        self.path.write_bytes(b'something else')
        with self.assertRaises(SystemExit):
            config.shader_bank_of({'JET2_SHADER_BANK': str(self.path)})

    def test_a_bank_inside_the_repository_stops_the_build(self):
        # it is made from the game's shaders (AGENTS rule 3)
        with self.assertRaises(SystemExit) as stopped:
            config.shader_bank_of({'JET2_SHADER_BANK': str(Path(__file__).resolve())})
        self.assertIn('inside', str(stopped.exception))


if __name__ == '__main__':
    unittest.main()
