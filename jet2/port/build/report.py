"""What the build found: failed units and, after a link attempt, the undefined names by subsystem."""
import collections
import re

# (subsystem, pattern of a demangled name). The first that fits wins.
SUBSYSTEMS = [
    ('network, online, sync, Discord', r'net::|HostNet|HostSync|HostDiscord|HostOnline|HostStreamModelled|HostGang|^inet_|^WSA|XNet|XOnline'),
    ('graphics (D3D, gpu::, XGraphics)', r'gpu::|D3D|^XG|IDirect3D'),
    ('sound (DirectSound, mixer, music)', r'DirectSound|DSound|XAudio|XACT|^Host(Sound|Music|Audio)'),
    ('input (pads, XInput, keyboard)', r'XInput|XGetDevice|^Host(Pad|Input|Rumble)|XInitDevices|XPeekDevices'),
    ('window, messages, rectangles', r'Window|MessageBox|MessageBeep|Cursor|Monitor|^(Set|Copy)Rect'),
    ('files and saves', r'File|Directory|^Find(First|Next|Close)|HostNativePath|_wfopen|GetOverlappedResult|XCreateSave|XFind|Volume|SetEndOfFile|GetDiskFree'),
    ('memory', r'Virtual|^Heap|^Local(Alloc|Free)|^Global|XPhysical|HostOwns|HostLow|HostReserve|^m(map|unmap|protect)$|^mincore$|GetProcessHeap|^KernelHeap|^Mm|WideBlockFreed|WideOwn|^HostHoldLow$|^GetSystemInfo$|^GetWriteWatch$|^IsBadReadPtr$|^g_image$'),
    ('Win32 kernel, threads, sync, time', r'Thread|CriticalSection|SRWLock|ConditionVariable|Event|Semaphore|Mutex|Wait|Sleep|Timer|Performance|TickCount|LocalTime|SystemTime|LastError|Process|APC|^Kernel|^CloseHandle$|^DuplicateHandle$|OutputDebug|GetEnvironmentVariable|^jet2_rdtsc$'),
    ('Win32 strings (lstr*, wsprintf, code pages)', r'^lstr|^w?v?sprintfA$|^wsprintf|^wvsprintf|WideChar|MultiByte'),
    ('C runtime and C++ library', r'^__|^std::|operator new|operator delete|^uname|^mem|^str|^_?[a-z]*printf|^_?wcs'),
    ('program entry', r'^main$'),
]
WIDE_HAZARD = re.compile(r'^jet2_(wcs|_wcs|sw|vsw|_snw)')


def classify(name):
    """The subsystem of a demangled undefined name. `name` of a wide-string function renamed by link.py counts as
    the C runtime."""
    if WIDE_HAZARD.match(name):
        return 'C runtime, 16-bit wide strings (renamed from newlib, whose wchar_t is 32 bits)'
    bare = re.sub(r'\(.*', '', name).strip()
    for subsystem, pattern in SUBSYSTEMS:
        if re.search(pattern, bare):
            return subsystem
    return 'other (functions of the game or host code itself)'


def compile_failures(paths, failed):
    lines, kinds = [], collections.Counter()
    for kind, failures in failed.items():
        for unit, log in sorted(failures.items()):
            errors = re.findall(r'^[^\n]*?(?:fatal )?error: [^\n]*', log.read_text(errors='replace'), re.M)
            first = errors[0] if errors else log.read_text(errors='replace')[-400:]
            lines.append(f'{kind} {unit}: {first}')
            message = re.sub(r'^[^ ]+ (fatal )?error: ', '', first)
            kinds[re.sub(r"'[^']*'", "'X'", message)] += 1
    (paths.out / 'compile-failures.txt').write_text(''.join(f'{line}\n' for line in lines))
    for message, count in kinds.most_common(20):
        print(f'  {count:4} {message}')


def undefined_report(paths, needers, demangled):
    """needers: {mangled name: [object names]}. Writes undefined.txt, grouped by the object that needs each name and
    classified by subsystem."""
    by_subsystem = collections.defaultdict(set)
    by_object = collections.defaultdict(list)
    for name, objects in needers.items():
        subsystem = classify(demangled[name])
        by_subsystem[subsystem].add(name)
        for obj in objects:
            by_object[obj].append((subsystem, demangled[name]))
    lines = [f'{len(needers)} undefined names, needed by {len(by_object)} objects', '', 'Totals by subsystem:']
    lines += [f'  {len(names):5} {subsystem}' for subsystem, names in sorted(by_subsystem.items(), key=lambda i: -len(i[1]))]
    lines += ['', 'By subsystem (name, then how many objects need it):']
    for subsystem, names in sorted(by_subsystem.items()):
        lines += ['', f'== {subsystem} ({len(names)}) ==']
        lines += [f'  {demangled[n]}  [{len(needers[n])}]' for n in sorted(names, key=lambda n: demangled[n])]
    lines += ['', 'By object:']
    for obj, names in sorted(by_object.items()):
        lines += ['', f'{obj} ({len(names)})']
        lines += [f'  [{subsystem.split(" (")[0]}] {name}' for subsystem, name in sorted(names)]
    (paths.out / 'undefined.txt').write_text(''.join(f'{line}\n' for line in lines))
    return {subsystem: len(names) for subsystem, names in by_subsystem.items()}
