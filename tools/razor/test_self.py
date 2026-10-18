"""Behavior tests use a synthetic ELF, never a game translation."""
import struct
import unittest

from razor_self import make_razor_self, runtime_symbols
import hashlib


def fixture():
    elf = bytearray(1024)
    names = b'\0.text\0.symtab\0.strtab\0.shstrtab\0.debug_info\0.ARM.exidx\0'
    strings = b'\0fn\0$t\0object\0$a\0$d\0'
    struct.pack_into('<16sHHIIIIIHHHHHH', elf, 0,
                     b'\x7fELF\x01\x01\x01'+b'\0'*9, 0xfe04, 40, 1,
                     0, 52, 640, 0, 52, 32, 1, 40, 7, 4)
    struct.pack_into('<8I', elf, 52, 1, 128, 0x81000000, 12, 32, 64, 5, 16)
    elf[128:160] = bytes(range(32))
    elf[400:400+len(names)] = names
    elf[350:350+len(strings)] = strings
    sections = [(0,0,0,0,0,0,0,0,0,0),
                (1,1,6,0x81000000,128,32,0,0,4,0),
                (7,2,0,0,192,64,3,3,4,16),
                (15,3,0,0,350,len(strings),0,0,1,0),
                (23,3,0,0,400,len(names),0,0,1,0),
                (33,1,0,0,480,16,0,0,1,0),
                (45,1,2,0x81000010,144,8,0,0,4,0)]
    for i, section in enumerate(sections):
        struct.pack_into('<10I', elf, 640+40*i, *section)
    struct.pack_into('<IIIBBH', elf, 208, 4, 0x81000000, 0, 0, 0, 1)
    struct.pack_into('<IIIBBH', elf, 224, 1, 0x81000005, 8, 0x12, 0, 1)
    struct.pack_into('<IIIBBH', elf, 240, 7, 0x81000010, 4, 0x11, 0, 1)
    stock = bytearray(4096+160)
    struct.pack_into('<I', stock, 0, 0x454353)
    for offset, value in ((0x30,4),(0x10,4096),(0x18,len(elf)),(0x40,160),
                          (0x48,224),(0x58,256)):
        struct.pack_into('<Q', stock, offset, value)
    stock[160:212] = elf[:52]
    struct.pack_into('<I',stock,160+32,0)
    struct.pack_into('<3H',stock,160+46,0,0,0)
    stock[224:256] = elf[52:84]
    struct.pack_into('<4Q', stock,256,4096+128,32,1,2)
    stock[4096+128:4096+160] = elf[128:160]
    stock[4096+130] = 99  # Stock tool's module-NID fixup is authoritative.
    return bytes(elf), bytes(stock)


class SelfTests(unittest.TestCase):
    def test_bpabi_division_extent_uses_next_function_and_preserves_thumb_entry(self):
        elf, stock = fixture()
        elf = bytearray(elf)
        strings = b'\0fn\0$t\0object\0$a\0$d\0__aeabi_ldivmod\0'
        elf[350:350+len(strings)] = strings
        struct.pack_into('<I', elf, 640+3*40+20, len(strings))
        struct.pack_into('<IIIBBH', elf, 224, 20, 0x81000001, 0, 0x12, 0, 1)
        struct.pack_into('<IIIBBH', elf, 240, 1, 0x81000011, 4, 0x12, 0, 1)
        result, info = make_razor_self(elf, stock)
        self.assertEqual(struct.unpack_from('<I', result, 4096+224+8)[0], 16)
        self.assertEqual(struct.unpack_from('<I', result, 4096+224+4)[0], 1)
        self.assertEqual(info['bpabi_division_extents'], 1)
        self.assertEqual(result[4096+128:4096+160], stock[4096+128:4096+160])

    def test_zero_size_import_stubs_have_bounded_extents_without_load_changes(self):
        elf, stock = fixture()
        elf = bytearray(elf)
        names = b'\0.text\0.symtab\0.strtab\0.shstrtab\0.debug_info\0.ARM.exidx\0.text.fstubs.Test\0'
        elf[400:400+len(names)] = names
        struct.pack_into('<I', elf, 640+4*40+20, len(names))
        struct.pack_into('<I', elf, 640+40, 56)
        # VitaSDK import stubs are ARM functions in executable 16-byte slots.
        # Their original FUNC symbols have st_size zero, including the final slot.
        struct.pack_into('<IIIBBH', elf, 224, 1, 0x81000000, 0, 0x12, 0, 1)
        struct.pack_into('<IIIBBH', elf, 240, 7, 0x81000010, 0, 0x12, 0, 1)
        result, info = make_razor_self(elf, stock)
        self.assertEqual(struct.unpack_from('<I', result, 4096+224+8)[0], 12)
        self.assertEqual(struct.unpack_from('<I', result, 4096+240+8)[0], 12)
        self.assertEqual(info['import_stub_extents'], 2)
        self.assertEqual(result[4096+128:4096+160], stock[4096+128:4096+160])

    def test_zero_size_ordinary_functions_are_not_inflated(self):
        elf, stock = fixture()
        elf = bytearray(elf)
        struct.pack_into('<I', elf, 224+8, 0)
        result, info = make_razor_self(elf, stock)
        self.assertEqual(struct.unpack_from('<I', result, 4096+224+8)[0], 0)
        self.assertEqual(info['import_stub_extents'], 0)

    def test_incomplete_import_slot_does_not_extend_beyond_its_section(self):
        elf, stock = fixture()
        elf = bytearray(elf)
        names = b'\0.text\0.symtab\0.strtab\0.shstrtab\0.debug_info\0.ARM.exidx\0.text.fstubs.Test\0'
        elf[400:400+len(names)] = names
        struct.pack_into('<I', elf, 640+4*40+20, len(names))
        struct.pack_into('<I', elf, 640+40, 56)
        struct.pack_into('<I', elf, 640+40+20, 31)
        struct.pack_into('<IIIBBH', elf, 224, 1, 0x81000000, 0, 0x12, 0, 1)
        struct.pack_into('<IIIBBH', elf, 240, 7, 0x81000010, 0, 0x12, 0, 1)
        result, info = make_razor_self(elf, stock)
        self.assertEqual(struct.unpack_from('<I', result, 4096+224+8)[0], 12)
        self.assertEqual(struct.unpack_from('<I', result, 4096+240+8)[0], 0)
        self.assertEqual(info['import_stub_extents'], 1)

    def test_import_data_mapping_is_arm_after_stub_conversion(self):
        elf, stock = fixture()
        elf = bytearray(elf)
        names = b'\0.text\0.symtab\0.strtab\0.shstrtab\0.debug_info\0.ARM.exidx\0.text.fstubs.Test\0'
        elf[400:400+len(names)] = names
        struct.pack_into('<I', elf, 640+4*40+20, len(names))
        struct.pack_into('<I', elf, 640+40, 56)
        # vita-elf-create replaces the NID data with ARM instructions, but
        # leaves the input assembly's $d mapping at the same entry address.
        struct.pack_into('<IIIBBH', elf, 208, 17, 0x81000000, 0, 0, 0, 1)
        struct.pack_into('<IIIBBH', elf, 224, 1, 0x81000000, 0, 0x12, 0, 1)
        struct.pack_into('<IIIBBH', elf, 240, 7, 0x81000010, 0, 0x12, 0, 1)
        result, _ = make_razor_self(elf, stock)
        self.assertEqual(struct.unpack_from('<I', result, 4096+208)[0], 14)
        self.assertEqual(result[4096+128:4096+160], stock[4096+128:4096+160])

    def test_module_identity_extent_preserves_process_parameters_and_load_bytes(self):
        elf, stock = fixture()
        elf = bytearray(elf)
        names = b'\0.text\0.symtab\0.strtab\0.shstrtab\0.debug_info\0.ARM.exidx\0.sceModuleInfo.rodata\0'
        elf[400:400+len(names)] = names
        struct.pack_into('<I', elf, 640+4*40+20, len(names))
        struct.pack_into('<H', elf, 48, 8)
        # This allocated record includes module info followed by process params.
        struct.pack_into('<10I', elf, 640+7*40,
                         56, 1, 2, 0x81000100, 496, 0x90, 0, 0, 4, 0)
        elf[496:496+0x90] = bytes(range(0x90))
        for size in (0x90, 0x5c):
            with self.subTest(size=size):
                struct.pack_into('<I', elf, 640+7*40+20, size)
                result, _ = make_razor_self(elf, stock)
                self.assertEqual(struct.unpack_from('<I', result, 4096+640+7*40+20)[0], 0x5c)
                self.assertEqual(result[4096+496:4096+496+0x90], elf[496:496+0x90])
                self.assertEqual(result[4096+128:4096+160], stock[4096+128:4096+160])

    def test_malformed_runtime_metadata_fails_with_clear_error(self):
        elf,stock=fixture()
        result,_=make_razor_self(elf,stock)
        for metadata in (None,{}, {'self_sha256':12},
                         {'self_sha256':hashlib.sha256(result).hexdigest(),'runtime_module':{}},
                         {'self_sha256':hashlib.sha256(result).hexdigest(),
                          'runtime_module':{'name':'test','fingerprint':0,
                          'segments':[{'base':0xffffffff,'size':64,'attributes':5}]}}):
            with self.subTest(metadata=metadata),self.assertRaises(ValueError):
                runtime_symbols(result,metadata)

    def test_runtime_mapping_requires_matching_fingerprint_and_segments(self):
        elf, stock=fixture()
        result,_=make_razor_self(elf,stock)
        metadata={'self_sha256':hashlib.sha256(result).hexdigest(),
                  'runtime_module':{'name':'test','fingerprint':0,
                                    'segments':[{'base':0x70000000,'size':64,'attributes':5}]}}
        self.assertEqual(runtime_symbols(result,metadata),[(0x70000004,8,'fn','test')])
        metadata['runtime_module']['fingerprint']=1
        with self.assertRaisesRegex(ValueError,'fingerprint'):
            runtime_symbols(result,metadata)
        metadata['runtime_module']['fingerprint']=0
        metadata['runtime_module']['segments'][0]['size']=63
        with self.assertRaisesRegex(ValueError,'size'):
            runtime_symbols(result,metadata)
    def test_symbols_mapping_and_load_bytes(self):
        elf, stock = fixture()
        result, info = make_razor_self(elf, stock)
        self.assertEqual(result[4096+128:4096+160], stock[4096+128:4096+160])
        self.assertEqual(struct.unpack_from('<Q',result,0x50)[0],4096+640)
        self.assertEqual(struct.unpack_from('<I',result,224+12)[0],0)
        self.assertEqual(struct.unpack_from('<I',result,4096+52+12)[0],0)
        self.assertEqual(struct.unpack_from('<I',result,4096+224+4)[0],5)
        self.assertEqual(struct.unpack_from('<I',result,4096+640+2*40+20)[0],64)
        self.assertEqual(struct.unpack_from('<I',result,4096+640+2*40+28)[0],3)
        self.assertEqual(result[4096+240:4096+256],bytes(16))
        self.assertEqual(struct.unpack_from('<I',result,4096+640+5*40+4)[0],0)
        self.assertEqual(struct.unpack_from('<I',result,4096+640+6*40+4)[0],1)
        self.assertEqual(info['function_symbols'],1)
        self.assertEqual(info['mapping_symbols'],1)
        self.assertEqual(struct.unpack_from('<Q',result,0x20)[0],len(result))

    def test_reject_compressed_and_truncated_input(self):
        elf, stock = fixture()
        compressed=bytearray(stock)
        struct.pack_into('<Q',compressed,256+16,2)
        with self.assertRaisesRegex(ValueError,'uncompressed'):
            make_razor_self(elf,compressed)
        with self.assertRaises(ValueError):
            make_razor_self(elf[:100],stock)

    def test_wider_linker_page_alignment_takes_the_self_alignment(self):
        # host_native links jsrf-native with -z max-page-size=0x10000 (its CMakeLists.txt), and vita-make-fself writes
        # 4 KiB pages: the VELF's load segments say p_align 0x10000, the stock SELF's 0x1000.
        elf, stock = fixture()
        elf, stock = bytearray(elf), bytearray(stock)
        struct.pack_into('<I', elf, 52+28, 0x10000)
        struct.pack_into('<I', stock, 224+28, 0x1000)
        result, _ = make_razor_self(bytes(elf), bytes(stock))
        self.assertEqual(struct.unpack_from('<I', result, 224+28)[0], 0x1000)        # the SELF's own table
        self.assertEqual(struct.unpack_from('<I', result, 4096+52+28)[0], 0x1000)    # the ELF view agrees with it
        self.assertEqual(result[4096+128:4096+160], stock[4096+128:4096+160])

    def test_program_headers_that_differ_beyond_alignment_are_refused(self):
        for field, value in ((1, 136), (2, 0x81000100), (5, 72), (6, 6)):
            with self.subTest(field=field):
                elf, stock = fixture()
                elf = bytearray(elf)
                struct.pack_into('<I', elf, 52+4*field, value)
                with self.assertRaisesRegex(ValueError, 'program headers differ'):
                    make_razor_self(bytes(elf), stock)
        # A SELF alignment that does not divide the VELF's is not a page size the linker's could have become.
        elf, stock = fixture()
        elf, stock = bytearray(elf), bytearray(stock)
        struct.pack_into('<I', elf, 52+28, 0x1000)
        struct.pack_into('<I', stock, 224+28, 0x10000)
        with self.assertRaisesRegex(ValueError, 'program headers differ'):
            make_razor_self(bytes(elf), bytes(stock))

    def test_reject_symbol_rewrite_inside_load_segment(self):
        elf, stock = fixture()
        changed=bytearray(elf)
        struct.pack_into('<I',changed,640+2*40+16,128)
        with self.assertRaisesRegex(ValueError,'load'):
            make_razor_self(changed,stock)


if __name__ == '__main__':
    unittest.main()
