"""Read a PS Vita core dump (psp2core-*.psp2dmp, or its .tmp while the kit was writing it).

The file is a gzip stream of an ET_CORE ELF32 ARM image with SCE notes (THREAD_INFO, THREAD_REG_INFO, MODULE_INFO, ...)
and PT_LOAD segments holding the process memory. This prints the process, every thread with its registers, and each
PC and LR resolved to a module and, with --symbols (the output of `arm-vita-eabi-nm -C -S <elf>`), to a function.

The record layouts were read off a real dump (docs/superpowers/notes/2026-10-27-vita-coredump-format.md); fields this
reader does not know are printed as raw words so a new dump can extend it.

Usage: python tools/vita/coredump.py <dump> [--symbols nm.txt] [--base 0x81000000] [--threads N]
"""
import argparse
import bisect
import re
import struct
import sys
import zlib

NOTE_NAMES = {0x1000: "COREFILE_INFO", 0x1001: "SYSTEM_INFO", 0x1002: "PROCESS_INFO", 0x1003: "THREAD_INFO",
              0x1004: "THREAD_REG_INFO", 0x1005: "MODULE_INFO", 0x1006: "LIBRARY_INFO", 0x101b: "STACK_INFO"}


def read_dump(path):
    """The decompressed ELF bytes: the gzip stream is read to its end, a truncated .tmp as far as it goes, a damaged
    one up to the damage."""
    with open(path, "rb") as file:
        raw = file.read()
    if raw[:2] != b"\x1f\x8b":
        return raw
    d = zlib.decompressobj(16 + zlib.MAX_WBITS)
    parts = []
    at, size = 0, 1 << 16
    while at < len(raw):
        before = d.copy()
        try:
            parts.append(d.decompress(raw[at:at + size]))
        except zlib.error as e:
            # A failed call gives nothing back, so the piece is read again in smaller ones, down to the byte that fails.
            d = before
            if size > 1:
                size //= 16
                continue
            sys.stderr.write("gzip stream is damaged (%s); reading what came before\n" % e)
            return b"".join(parts)
        at += size
    parts.append(d.flush())
    return b"".join(parts)


def program_headers(elf):
    e_phoff = struct.unpack_from("<I", elf, 28)[0]
    e_phnum = struct.unpack_from("<H", elf, 44)[0]
    return [struct.unpack_from("<IIIIIIII", elf, e_phoff + 32 * i) for i in range(e_phnum)]


def notes(elf, phs):
    """{name: bytes} of every note in the PT_NOTE segments."""
    out = {}
    for p in phs:
        if p[0] != 4:
            continue
        data = elf[p[1]:p[1] + p[4]]
        i = 0
        while i + 12 <= len(data):
            namesz, descsz, ntype = struct.unpack_from("<III", data, i)
            i += 12
            name = data[i:i + namesz].rstrip(b"\0").decode("latin1")
            i += (namesz + 3) & ~3
            out[name or NOTE_NAMES.get(ntype, "0x%x" % ntype)] = data[i:i + descsz]
            i += (descsz + 3) & ~3
    return out


def records(note):
    """The records of an SCE note: an 8-byte header (the note's kind and its version), then records that each begin
    with their own size in bytes (THREAD_INFO 0xC8, THREAD_REG_INFO 0x178, read off a real dump); a note whose records
    carry no size (STACK_INFO's 16-byte rows) is returned whole."""
    body = note[8:]
    out, i = [], 0
    while i + 4 <= len(body):
        size = struct.unpack_from("<I", body, i)[0]
        if size < 8 or i + size > len(body):
            break
        out.append(body[i:i + size])
        i += size
    return out if out and i == len(body) else [body]


def cstring(buf, offset):
    end = buf.find(b"\0", offset)
    return buf[offset:end if end >= 0 else len(buf)].decode("latin1", "replace")


def load_segments(phs):
    return sorted((p[3], p[3] + p[5]) for p in phs if p[0] == 1)


def module_names(note):
    """The module names of MODULE_INFO (the segment table's layout is not decoded yet: addresses are resolved through
    the PT_LOAD segments and --symbols instead)."""
    printable = re.compile(b"[" + bytes([0x20]) + b"-" + bytes([0x7e]) + b"]{3,}" + bytes([0]))
    return [m.group()[:-1].decode("latin1") for m in printable.finditer(note)][:40]


class Symbols:
    def __init__(self, path, base):
        self.names, self.starts = [], []
        for line in open(path, encoding="utf-8", errors="replace"):
            parts = line.rstrip("\n").split(" ", 3)
            if len(parts) == 4 and parts[3]:
                self.names.append((int(parts[0], 16) + base, int(parts[1], 16), parts[3]))
        self.names.sort()
        self.starts = [n[0] for n in self.names]

    def resolve(self, address):
        i = bisect.bisect_right(self.starts, address) - 1
        if i >= 0 and address < self.names[i][0] + max(2, self.names[i][1]):
            return "%s+0x%x" % (self.names[i][2], address - self.names[i][0])
        return None


def where(address, segments, syms):
    """'0x82cd9f76 (function+0x10)' for a code address; 'unmapped' when no PT_LOAD segment holds it."""
    sym = syms.resolve(address & ~1) if syms else None
    mapped = any(start <= address < end for start, end in segments)
    return "0x%08x%s%s" % (address, " (%s)" % sym if sym else "", "" if mapped else " unmapped")


def thread_name(rec):
    m = re.search(rb"[\x20-\x7e]{2,}", rec[4:64])
    return m.group().decode("latin1") if m else ""


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("dump")
    ap.add_argument("--symbols", help="arm-vita-eabi-nm -C -S of the arm's ELF (lines 'addr size T name')")
    ap.add_argument("--base", type=lambda s: int(s, 0), default=0, help="load address minus the ELF's link address")
    ap.add_argument("--threads", type=int, default=64)
    args = ap.parse_args()

    elf = read_dump(args.dump)
    if elf[:4] != b"\x7fELF":
        sys.exit("not an ELF core after decompression")
    phs = program_headers(elf)
    n = notes(elf, phs)
    segments = load_segments(phs)
    names = module_names(n["MODULE_INFO"]) if "MODULE_INFO" in n else []
    syms = Symbols(args.symbols, args.base) if args.symbols else None

    if "PROCESS_INFO" in n:
        pi = n["PROCESS_INFO"]
        path = re.search(rb"[\x20-\x7e]{4,}:[\x20-\x7e]+", pi)
        pid = struct.unpack_from("<I", pi, 8)[0]
        print("process 0x%x %s" % (pid, path.group().decode("latin1") if path else ""))
    print("memory: %d segments, %.1f MB" % (len(segments), sum(e - s for s, e in segments) / 1e6))
    print("modules: " + ", ".join(names))

    info = {struct.unpack_from("<I", r, 4)[0]: r for r in records(n["THREAD_INFO"])} if "THREAD_INFO" in n else {}
    regs = records(n["THREAD_REG_INFO"]) if "THREAD_REG_INFO" in n else []
    print("threads: %d" % len(regs))
    for rec in regs[:args.threads]:
        words = struct.unpack_from("<%dI" % (len(rec) // 4), rec)
        tid = words[1]           # word 0 is the record's size
        r = words[2:18]          # r0..r15 follow the thread id (read off a real dump: sp, lr, pc at r13-r15)
        cpsr = words[18]
        name = thread_name(info.get(tid, b""))
        print("thread 0x%08x %-28s pc %s" % (tid, name, where(r[15], segments, syms)))
        print("    lr %s  sp 0x%08x  cpsr 0x%08x%s" % (where(r[14], segments, syms), r[13], cpsr,
                                                     " (Thumb)" if cpsr & 0x20 else ""))
        print("    r0-r3 %08x %08x %08x %08x  r4-r7 %08x %08x %08x %08x" % tuple(r[:8]))
        print("    r8-r12 %08x %08x %08x %08x %08x" % tuple(r[8:13]))
        extra = words[19:25]
        print("    next words %s" % " ".join("%08x" % w for w in extra))


if __name__ == "__main__":
    main()
