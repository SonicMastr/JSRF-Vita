"""The XBE's bytes by virtual address, and the symbol files that describe its functions (spec M13-D1).

The translator reads the user's own default.xbe; nothing it reads or writes is committed (AGENTS rule 3).
"""
import csv
import struct
from pathlib import Path

# The kernel thunk table (spec §4: 0x001C3F60, 120 imports). In the XBE file each entry is 0x80000000 | ordinal.
THUNK_TABLE = 0x001C3F60
THUNK_COUNT = 120

# The sections that hold code and those that hold data, by name, as tools/ghidra/ExportSymbols.java has them.
CODE_SECTIONS = {".text", "D3D", "DSOUND", "MMATRIX", "XGRPH", "XPP"}
DATA_SECTIONS = {".rdata", ".data"}


def section_named(image, va, names):
    """The (start, end, name) of the section of `names` that holds `va` in `image` (an Image, or a test's image with
    a `sections` list of the same shape), or None."""
    for vaddr, vsize, raw, rawsize, name in getattr(image, "sections", ()):
        if name in names and vaddr <= va < vaddr + vsize:
            return vaddr, vaddr + vsize, name
    return None


def is_code_address(image, va):
    return section_named(image, va, CODE_SECTIONS) is not None


class Image:
    """The XBE's sections, read by virtual address."""

    def __init__(self, path):
        self.data = Path(path).read_bytes()
        d = self.data
        if d[:4] != b"XBEH":
            raise ValueError(f"{path}: not an XBE (no XBEH magic)")
        self.base = struct.unpack_from("<I", d, 0x104)[0]
        count = struct.unpack_from("<I", d, 0x11C)[0]
        headers = struct.unpack_from("<I", d, 0x120)[0] - self.base
        self.sections = []
        for i in range(count):
            flags, vaddr, vsize, raw, rawsize, name_addr = struct.unpack_from("<6I", d, headers + i * 56)
            self.sections.append((vaddr, vsize, raw, rawsize, self.cstring(name_addr)))

    def cstring(self, va):
        off = va - self.base
        end = self.data.index(b"\0", off)
        return self.data[off:end].decode("ascii", "replace")

    def section_of(self, va):
        for vaddr, vsize, raw, rawsize, name in self.sections:
            if vaddr <= va < vaddr + max(vsize, rawsize):
                return name
        return None

    def read(self, va, n):
        """`n` bytes at `va`; bytes past a section's raw data (its zero fill) read as zero."""
        for vaddr, vsize, raw, rawsize, name in self.sections:
            if vaddr <= va < vaddr + max(vsize, rawsize):
                off = va - vaddr
                have = self.data[raw + off: raw + min(rawsize, off + n)] if off < rawsize else b""
                return have + b"\0" * (n - len(have))
        if self.base <= va < self.base + 0x1000:   # the image header
            off = va - self.base
            return self.data[off:off + n]
        raise ValueError(f"0x{va:08X} is in no section")

    def dword(self, va):
        return struct.unpack("<I", self.read(va, 4))[0]


class Function:
    __slots__ = ("address", "size", "origin", "name", "section")

    def __init__(self, address, size, origin, name, section):
        self.address, self.size, self.origin, self.name, self.section = address, size, origin, name, section


class Program:
    """The functions of symbols/functions.csv and discovered_functions.csv, the XDK table, and the call graph."""

    def __init__(self, symbols_dir):
        s = Path(symbols_dir)
        self.functions = {}
        for row in csv.DictReader((s / "functions.csv").read_text(encoding="utf-8").splitlines()):
            a = int(row["address"], 16)
            self.functions[a] = Function(a, int(row["size"]), row["origin"], row["name"], row["section"])
        discovered = s / "discovered_functions.csv"
        if discovered.exists():
            for row in csv.DictReader(discovered.read_text(encoding="utf-8").splitlines()):
                a = int(row["address"], 16)
                self.functions[a] = Function(a, int(row["size"]), row["origin"], f"sub_{a:08X}", row["section"])
        # Code addresses stored in data (calls.csv `data` rows: jump tables, vtables, other function pointers), by the
        # site of the dword. Switch recovery reads a jump table's entries from them.
        self.table_entries = {}
        calls = s / "calls.csv"
        if calls.exists():
            for row in csv.DictReader(calls.read_text(encoding="utf-8").splitlines()):
                if row["kind"] == "data" and row["target"]:
                    self.table_entries[int(row["site"], 16)] = int(row["target"], 16)

    def entries(self):
        return set(self.functions)
