"""Hand-assembled x86 functions for the translator's end-to-end tests (spec M13 §2.1 criterion 4).

`tests/recomp/fixtures.py` lists them; recomp.py --fixtures translates them into the build tree, and
tests/game/test_recomp_fixtures.cpp runs the translations on a guest-memory buffer and checks what they compute. Each
fixture states the disassembly it expects, which load() checks, so a mistyped byte fails the build instead of testing
something else.
"""
import importlib.util
import struct

from image import Function

FIXTURE_ORIGIN = "game"


class FixtureImage:
    """The fixtures' code, by address. Other addresses read as zeros."""

    def __init__(self, blobs):
        self.blobs = blobs   # [(address, bytes)]

    def read(self, va, n):
        out = bytearray(n)
        for address, data in self.blobs:
            for i in range(n):
                k = va + i - address
                if 0 <= k < len(data):
                    out[i] = data[k]
        return bytes(out)

    def dword(self, va):
        return struct.unpack("<I", self.read(va, 4))[0]


class FixtureProgram:
    def __init__(self, functions, tables):
        self.functions = functions
        self.xdk = {}
        self.table_entries = tables
        self.symbols_dir = None

    def entries(self):
        return set(self.functions)


def load(path):
    spec = importlib.util.spec_from_file_location("recomp_fixtures", path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    blobs, functions, tables = [], {}, {}
    import flow as fl
    for fx in module.FIXTURES:
        code = bytes.fromhex(fx["code"].replace(" ", ""))
        blobs.append((fx["address"], code))
        for entry in fx.get("entries", [fx["address"]]):
            functions[entry] = Function(entry, len(code), FIXTURE_ORIGIN, fx["name"], ".text")
        for table, targets in fx.get("tables", {}).items():
            for k, t in enumerate(targets):
                tables[table + 4 * k] = t
                blobs.append((table + 4 * k, struct.pack("<I", t)))
    image = FixtureImage(blobs)
    # Check each fixture's bytes against the disassembly it states.
    decoder = fl.Decoder(image)
    for fx in module.FIXTURES:
        a = fx["address"]
        for expected in fx["asm"]:
            insn = decoder.at(a)
            got = f"{insn.mnemonic} {insn.op_str}".strip()
            if got != expected:
                raise ValueError(f"fixture {fx['name']} at 0x{a:08X}: bytes decode as '{got}', not '{expected}'")
            a += insn.size
    return image, FixtureProgram(functions, tables), set(functions)
