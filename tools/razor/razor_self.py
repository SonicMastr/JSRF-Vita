"""Add Razor's symbol view to a stock *uncompressed* VitaSDK SELF.

Nevak's recipe: https://gist.github.com/Nevak/e5c8130f89656f4f5619e894f2bb8615
The stock tool owns authentication/control records and its module-NID fixup.
This tool owns only the section/symbol view, never guest code or load addresses.
"""
import argparse
import hashlib
import json
from pathlib import Path
import struct


def checked(data, offset, size):
    if offset < 0 or size < 0 or offset + size > len(data):
        raise ValueError('truncated ELF/SELF record')
    return data[offset:offset+size]


def unpack(fmt, data, offset):
    return struct.unpack(fmt, checked(data, offset, struct.calcsize(fmt)))


def make_razor_self(elf, stock):
    header = unpack('<16sHHIIIIIHHHHHH', elf, 0)
    if header[0][:7] != b'\x7fELF\x01\x01\x01' or header[2] != 40 or header[1] != 0xfe04:
        raise ValueError('expected little-endian ARM32 ET_SCE_RELEXEC VELF')
    _, _, _, _, _, phoff, shoff, _, ehsize, phsize, phnum, shsize, shnum, shstrings = header
    if (ehsize,phsize,shsize) != (52,32,40) or not phnum or not shnum or shstrings >= shnum:
        raise ValueError('unsupported ELF header/table sizes')
    phdrs = [unpack('<8I',elf,phoff+i*32) for i in range(phnum)]
    sections = [unpack('<10I',elf,shoff+i*40) for i in range(shnum)]
    if unpack('<I',stock,0)[0] != 0x454353:
        raise ValueError('expected stock VitaSDK SELF')
    header_len = unpack('<Q',stock,0x10)[0]
    elf_header = unpack('<Q',stock,0x40)[0]
    self_phoff = unpack('<Q',stock,0x48)[0]
    segments_off = unpack('<Q',stock,0x58)[0]
    if header_len < segments_off+phnum*32 or len(stock) < header_len:
        raise ValueError('invalid SELF header extent')
    stock_ehdr = unpack('<16sHHIIIIIHHHHHH',stock,elf_header)
    # vita-make-fself clears section metadata and toolchain flags in the SELF
    # header. Code identity is the machine/type/entry/program-table tuple.
    if any(stock_ehdr[i] != header[i] for i in (0,1,2,3,4,5,8,9,10)):
        raise ValueError('SELF and VELF headers differ')
    payload = bytearray(elf)
    load_ranges = []
    self_alignments = []
    for i, ph in enumerate(phdrs):
        own = unpack('<8I',stock,self_phoff+i*32)
        # vita-make-fself writes a 4 KiB page as each load segment's p_align
        # (0x1000), while host_native links jsrf-native with
        # -z max-page-size=0x10000 (host_native/CMakeLists.txt), so the VELF
        # says 0x10000. The alignment is not a load address: every other field
        # must match, and the SELF's alignment must be a power of two dividing
        # the VELF's. The result's ELF view then takes the SELF's alignment, so
        # both views agree as they did with 4 KiB pages.
        align = own[7]
        same_page = align == ph[7] or (align and not align & (align-1) and ph[7] % align == 0)
        if own[:7] != ph[:7] or not same_page:
            raise ValueError('SELF and VELF program headers differ')
        self_alignments.append(align)
        offset,length,compression,encryption = unpack('<4Q',stock,segments_off+i*32)
        if compression != 1 or encryption != 2 or length != ph[4]:
            raise ValueError('expected uncompressed plain SELF segments')
        checked(elf,ph[1],ph[4])
        # Includes the module NID patched by vita-make-fself, not the original.
        payload[ph[1]:ph[1]+ph[4]] = checked(stock,offset,length)
        if ph[0] == 1:
            load_ranges.append((ph[1],ph[1]+ph[4]))

    def writable(offset,size):
        checked(payload,offset,size)
        if any(offset < end and offset+size > start for start,end in load_ranges):
            raise ValueError('symbol/header rewrite overlaps a load segment')

    writable(phoff,phnum*32)
    for i, align in enumerate(self_alignments):
        struct.pack_into('<I',payload,phoff+i*32+28,align)
    writable(shoff,shnum*40)
    names_section = sections[shstrings]
    names = checked(payload,names_section[4],names_section[5])

    def name(table,index):
        if index >= len(table) or table.find(b'\0',index) < 0:
            raise ValueError('invalid string table index')
        return table[index:table.find(b'\0',index)]

    functions = mapping = import_stub_extents = bpabi_division_extents = 0
    found_symtab = False
    for section_index, section in enumerate(sections):
        sec_name = name(names,section[0])
        offset,size = section[4:6]
        if sec_name == b'.sceModuleInfo.rodata' and size == 0x90:
            # VitaSDK includes the adjacent 0x34-byte process parameters in
            # this section. Razor 3.60's RELEXEC identity reader requires the
            # module-info structure's exact 0x5C extent (PSP2Razor.dll RVA
            # 0x30BE5D). Change only the section view, never either record.
            struct.pack_into('<I',payload,shoff+section_index*40+20,0x5c)
        if section[1] == 2:
            found_symtab = True
            if section[9] != 16 or size % 16 or section[6] >= shnum:
                raise ValueError('invalid symbol table')
            writable(offset,size)
            strings_section = sections[section[6]]
            strings = checked(payload,strings_section[4],strings_section[5])
            # GCC 15 libgcc/config/arm/bpabi.S omits FUNC_END for these two
            # 64-bit division wrappers. The linked Thumb functions consequently
            # have size zero. Actual PFT's main-thread root failure at the
            # __aeabi_ldivmod entry confirmed the missing range. Use the next
            # distinct function in the same executable section, preserving the
            # Thumb entry bit; do not infer extents for other zero-size functions.
            function_starts = {}
            division_starts = []
            for j in range(size//16):
                candidate = unpack('<IIIBBH',payload,offset+j*16)
                section_id = candidate[5]
                if (candidate[3]&15) != 2 or not 0 < section_id < shnum:
                    continue
                source_section = sections[section_id]
                start = candidate[1]&~1
                if ((source_section[2]&6) != 6 or
                        not source_section[3] <= start < source_section[3]+source_section[5]):
                    continue
                function_starts.setdefault(section_id,set()).add(start)
                if (candidate[2] == 0 and candidate[1]&1 and
                        name(strings,candidate[0]) in (b'__aeabi_ldivmod',b'__aeabi_uldivmod')):
                    division_starts.append((section_id,start))
            division_bounds = {}
            for section_id,start in division_starts:
                following = [value for value in function_starts[section_id] if value > start]
                if following:
                    division_bounds[(section_id,start)] = min(following)-start
            # VitaSDK's generated .vitalink.fstubs.* sections become
            # .text.fstubs.* in vita-elf-create. vita-toolchain's
            # src/vita-libs-gen/vita-libs-gen.c emits three words followed by
            # .align 4, with no .size: ARM import functions occupy 16-byte slots
            # with zero-size FUNC symbols. sce-elf.c's sce_elf_rewrite_stubs
            # replaces the first three words with ARM instructions and clears
            # the fourth padding word; its original $d mapping is now stale.
            # Actual Razor PFT reports a missing root at sceDisplaySetFrameBuf
            # when that extent is absent. Bound each slot by the next distinct
            # function or section end; leave other zero-size symbols unchanged.
            import_starts = {}
            for j in range(size//16):
                candidate = unpack('<IIIBBH',payload,offset+j*16)
                section_id = candidate[5]
                if (candidate[3]&15) != 2 or not 0 < section_id < shnum:
                    continue
                source_section = sections[section_id]
                if (source_section[2]&6) != 6 or not name(names,source_section[0]).startswith(b'.text.fstubs.'):
                    continue
                start = candidate[1]
                if source_section[3] <= start < source_section[3]+source_section[5]:
                    import_starts.setdefault(section_id,set()).add(start)
            import_bounds = {}
            for section_id, starts in import_starts.items():
                ordered = sorted(starts)
                end = sections[section_id][3]+sections[section_id][5]
                for start, next_start in zip(ordered,ordered[1:]+[end]):
                    if start%4 == 0 and next_start-start == 16:
                        import_bounds[(section_id,start)] = 12
            arm_mapping_name = strings.find(b'\0$a\0')
            if arm_mapping_name >= 0:
                arm_mapping_name += 1
            kept = []
            # Keep all function and mapping symbols; never discard small hot
            # functions to meet an undocumented Razor recursion limit.
            for j in range(size//16):
                symbol = list(unpack('<IIIBBH',payload,offset+j*16))
                symbol_name = name(strings,symbol[0])
                is_mapping = symbol_name[:2] in (b'$t',b'$a',b'$d')
                if j == 0:
                    if any(symbol):
                        raise ValueError('invalid null symbol')
                    kept.append((j, symbol))
                    continue
                if symbol[5] == 0 or ((symbol[3]&15) != 2 and not is_mapping):
                    continue
                if symbol[5] >= shnum:
                    continue
                sec_addr = sections[symbol[5]][3]
                if symbol[1] < sec_addr:
                    raise ValueError('symbol precedes its section')
                if symbol_name[:2] == b'$d' and (symbol[5],symbol[1]) in import_bounds:
                    if arm_mapping_name < 0:
                        raise ValueError('import stubs require an existing ARM mapping name')
                    symbol[0] = arm_mapping_name
                if (symbol[3]&15) == 2 and symbol[2] == 0:
                    extent = import_bounds.get((symbol[5],symbol[1]))
                    if extent is not None:
                        symbol[2] = extent
                        import_stub_extents += 1
                    extent = division_bounds.get((symbol[5],symbol[1]&~1))
                    if extent is not None:
                        symbol[2] = extent
                        bpabi_division_extents += 1
                # Razor's RELEXEC reader adds sh_addr to st_value. Thumb's
                # low bit survives subtraction of the aligned section base.
                symbol[1] -= sec_addr
                functions += (symbol[3]&15) == 2
                mapping += is_mapping
                kept.append((j, symbol))
            payload[offset:offset+size] = b'\0'*size
            for j,symbol in kept:
                struct.pack_into('<IIIBBH',payload,offset+j*16,*symbol)
            # Nevak's debug-SELF recipe preserves sh_size/sh_info for module
            # matching. Original slots also retain the local/global boundary.
        # DWARF relocations reference absolute symbols. Hide this conflicting
        # non-runtime view; preserve allocated unwind/SCE relocation sections.
        elif not (section[2]&2) and (sec_name.startswith(b'.debug_') or section[1] in (4,9)):
            struct.pack_into('<I',payload,shoff+section_index*40+4,0)
            struct.pack_into('<I',payload,shoff+section_index*40+20,0)
    if not found_symtab or not functions:
        raise ValueError('VELF has no function symbols')
    result = bytearray(stock[:header_len])+payload
    struct.pack_into('<Q',result,0x20,len(result))
    struct.pack_into('<Q',result,0x50,header_len+shoff)
    result[elf_header:elf_header+52] = payload[:52]
    struct.pack_into('<I',result,elf_header+36,stock_ehdr[7])
    for i,ph in enumerate(phdrs):
        struct.pack_into('<I',result,self_phoff+i*32+12,0)
        struct.pack_into('<I',result,header_len+phoff+i*32+12,0)
        struct.pack_into('<4Q',result,segments_off+i*32,header_len+ph[1],ph[4],1,2)
    return bytes(result), {'function_symbols':functions,'mapping_symbols':mapping,
                           'import_stub_extents':import_stub_extents,
                           'bpabi_division_extents':bpabi_division_extents,
                           'velf_sha256':hashlib.sha256(elf).hexdigest(),
                           'stock_self_sha256':hashlib.sha256(stock).hexdigest(),
                           'razor_self_sha256':hashlib.sha256(result).hexdigest()}


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('velf',type=Path)
    parser.add_argument('stock_self',type=Path)
    parser.add_argument('output',type=Path)
    args=parser.parse_args()
    if args.output.resolve() in (args.velf.resolve(),args.stock_self.resolve()):
        parser.error('output must be separate from inputs')
    try:
        result,info=make_razor_self(args.velf.read_bytes(),args.stock_self.read_bytes())
    except ValueError as error:
        parser.exit(1,f'razor SELF: {error}\n')
    args.output.write_bytes(result)
    args.output.with_suffix(args.output.suffix+'.json').write_text(json.dumps(info,indent=2)+'\n',encoding='utf-8')
    print(f"razor SELF: {info['function_symbols']} functions, {info['mapping_symbols']} mapping symbols")


def runtime_symbols(self_data, metadata):
    """Resolve this exact SELF against TMServer's ordered runtime segments."""
    if not isinstance(metadata,dict) or not isinstance(metadata.get('self_sha256'),str):
        raise ValueError('missing or malformed runtime metadata SELF digest')
    if hashlib.sha256(self_data).hexdigest() != metadata['self_sha256'].lower():
        raise ValueError('capture metadata SELF digest mismatch')
    module=metadata.get('runtime_module')
    if (not isinstance(module,dict) or not isinstance(module.get('name'),str)
            or type(module.get('fingerprint')) is not int
            or not isinstance(module.get('segments'),list)):
        raise ValueError('missing or malformed runtime module metadata')
    segments=module['segments']
    for segment in segments:
        if (not isinstance(segment,dict) or any(type(segment.get(key)) is not int
                for key in ('base','size','attributes'))
                or not 0<=segment['base']<2**32 or not 0<segment['size']<=2**32
                or segment['base']+segment['size']>2**32 or segment['attributes']<0):
            raise ValueError('invalid runtime segment range/attributes')
    if unpack('<I',self_data,0)[0]!=0x454353:
        raise ValueError('expected Razor SELF')
    base=unpack('<Q',self_data,0x10)[0]
    elf=checked(self_data,base,len(self_data)-base)
    header=unpack('<16sHHIIIIIHHHHHH',elf,0)
    if (header[0][:7]!=b'\x7fELF\x01\x01\x01' or header[1]!=0xfe04
            or header[2]!=40 or (header[8],header[9],header[11])!=(52,32,40)):
        raise ValueError('unsupported runtime SELF ELF header')
    phdrs=[unpack('<8I',elf,header[5]+i*32) for i in range(header[10])]
    entry=header[4]
    if entry>>30 >= len(phdrs):
        raise ValueError('invalid module-info segment')
    module_info=phdrs[entry>>30][1]+(entry&0x3fffffff)
    fingerprint=unpack('<I',elf,module_info+0x34)[0]
    if fingerprint != module['fingerprint']:
        raise ValueError('runtime module fingerprint differs from SELF')
    loads=[ph for ph in phdrs if ph[0]==1]
    if len(segments)!=len(loads):
        raise ValueError('runtime segment count differs from SELF')
    for ph,segment in zip(loads,segments):
        if ph[5]!=segment['size'] or (ph[6]&7)!=(segment['attributes']&7):
            raise ValueError('runtime segment size/permissions differ from SELF')
    sections=[unpack('<10I',elf,header[6]+i*40) for i in range(header[12])]
    result=[]
    for section in sections:
        if section[1]!=2:
            continue
        if section[9]!=16 or section[5]%16 or section[6]>=len(sections):
            raise ValueError('invalid SELF symbol table')
        strings_section=sections[section[6]]
        strings=checked(elf,strings_section[4],strings_section[5])
        for j in range(section[5]//16):
            symbol=unpack('<IIIBBH',elf,section[4]+j*16)
            if (symbol[3]&15)!=2 or not symbol[2] or symbol[5]>=len(sections):
                continue
            address=sections[symbol[5]][3]+symbol[1]
            matched=[(ph,segment) for ph,segment in zip(loads,segments)
                     if ph[2]<=(address&~1)<ph[2]+ph[5]]
            if len(matched)!=1:
                raise ValueError('function is not in exactly one load segment')
            ph,segment=matched[0]
            if (address&~1)+symbol[2]>ph[2]+ph[5]:
                raise ValueError('function exceeds its load segment')
            if symbol[0]>=len(strings):
                raise ValueError('symbol name exceeds string table')
            end=strings.find(b'\0',symbol[0])
            if end<0:
                raise ValueError('unterminated symbol name')
            name=strings[symbol[0]:end].decode('utf-8',errors='replace')
            result.append((segment['base']+(address&~1)-ph[2],symbol[2],name,module['name']))
    if not result:
        raise ValueError('SELF has no mapped functions')
    return result


if __name__ == '__main__':
    main()
