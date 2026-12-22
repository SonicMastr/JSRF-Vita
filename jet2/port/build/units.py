"""Which source files are compiled, and why a host file is not."""

GAME_FOLDERS = ('JSRF/', 'MUSASHI/', 'CRI/', 'XDK/Uuid/', 'ENGINE/')   # build.py's UNITS, and the NEON engine

# Host files that are not compiled at all: each needs something the Vita does not have. A host file not listed here is
# tried, and one that fails is reported with its first error.
LEFT_OUT = {
    'gpu_vulkan.cpp': 'the Vulkan renderer: a libgxm renderer replaces it',
    'gpu_metal.mm': "macOS's Metal renderer",
    'dxc.cpp': 'loads the DXC HLSL compiler at run time: the Vita has none',
    'lowmem.cpp': 'Windows 64-bit only (forces allocations above 4 GB)',
    'discord.cpp': "Discord's IPC pipe: VitaSDK has no Unix-domain sockets (sys/un.h)",
    'net.cpp': 'online play over BSD sockets: VitaSDK has no sys/ioctl.h (posix/winsock2.h needs it)',
    'online.cpp': 'the same (sockets)',
    'sync.cpp': 'the same (sockets)',
    'profile.cpp': "Windows' profiler (Jet2's WINDOWS_ONLY)",
    'posix/kernel.cpp': 'the Win32 layer over POSIX signals (SuspendThread), st_mtim and thread CPU clocks, none of '
                        'which the Vita has: the Vita Win32 shim replaces it',
    'posix/memory.cpp': 'the Xbox memory functions over mmap with a map of a 47-bit address space, and main(): the '
                        'Vita has no mmap, its memory file replaces it (and calls game_main())',
}


def game_units(paths):
    return sorted(p for p in paths.source.rglob('*')
                  if p.suffix in ('.c', '.cpp') and p.relative_to(paths.source).as_posix().startswith(GAME_FOLDERS))


def host_units(paths):
    found = sorted(paths.host_source.glob('*.cpp')) + sorted((paths.host_source / 'posix').glob('*.cpp'))
    found = [p for p in found if p.relative_to(paths.host_source).as_posix() not in LEFT_OUT]
    # an edited copy stands for its original
    return [paths.host_patched / p.name if (paths.host_patched / p.name).is_file() else p for p in found]


def host_root(paths, path):
    """The folder a host unit's name is relative to."""
    return paths.host_patched if paths.host_patched in path.parents else paths.host_source


def object_name(path, root):
    return path.relative_to(root).as_posix().replace('/', '__') + '.o'
