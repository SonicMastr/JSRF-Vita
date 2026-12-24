"""Which source files are compiled, and why a host file is not."""
import config

GAME_FOLDERS = ('JSRF/', 'MUSASHI/', 'CRI/', 'XDK/Uuid/', 'ENGINE/',   # build.py's UNITS, and the NEON engine
                'XDK/XGraphics/s3_')   # DXT compression, which build.py takes from the XDK's x86 xgraphics.lib

# Host files that are not compiled at all: each needs something the Vita does not have. A host file not listed here is
# tried, and one that fails is reported with its first error.
LEFT_OUT = {
    'gpu_vulkan.cpp': 'the Vulkan renderer: a libgxm renderer replaces it',
    'gpu_metal.mm': "macOS's Metal renderer",
    'dxc.cpp': 'loads the DXC HLSL compiler at run time: the Vita has none',
    'lowmem.cpp': 'Windows 64-bit only (forces allocations above 4 GB)',
    'discord.cpp': "Discord's IPC pipe: VitaSDK has no Unix-domain sockets; stubs/discord.cpp does nothing",
    'net.cpp': 'online play over BSD sockets; jet2/port/stubs says there is no session (stubs/net.cpp)',
    'online.cpp': 'the online world (sockets); stubs/online.cpp says it is not available',
    'sync.cpp': 'the save kept on a server (sockets); stubs/sync.cpp does nothing',
    'skins.cpp': 'character skins from mods/ and from other online players; stubs/skins.cpp has none',
    'music.cpp': 'the custom soundtrack, encoded by the PC launcher; stubs/music.cpp has no songs',
    'cover.cpp': 'line coverage for tests by breakpoints (Windows only)',
    'dsp56300.cpp': "the effects processor's interpreter: jet2/port/audio's engine replaces it (audio/sound_patches.py)",
    'watch.cpp': "texture memory watched by Windows' MEM_WRITE_WATCH (9 MB of tables); stubs/watch.cpp watches nothing",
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


def platform_units():
    """The Vita platform layer (jet2/port/platform), when this branch has it. src/pc is its stand-in for tests on a
    PC."""
    src = config.PORT / 'platform' / 'src'
    return sorted(p for p in src.rglob('*.cpp') if p.relative_to(src).parts[0] != 'pc')


# Port files that are not compiled: each is a stand-in for another.
PORT_LEFT_OUT = {
    'calls/platform_std.cpp': "the PC tests' platform (std::thread); calls/platform_vita.cpp is the port's",
}


def port_units():
    """This port's own host-side files: the offline stubs, the renderer, the entry point, the device layer's change tracking,
    the sound engine, the route player (input), the per-class timers, the frame digest, the call split (spec M30) and
    the stage's list job (game, spec M35)."""
    return sorted(p for folder in ('stubs', 'gxm', 'host', 'device', 'audio', 'input', 'profile', 'digest', 'calls', 'game')
                  for p in (config.PORT / folder).glob('*.cpp')
                  if p.relative_to(config.PORT).as_posix() not in PORT_LEFT_OUT)


def host_root(paths, path):
    """The folder a host unit's name is relative to."""
    return paths.host_patched if paths.host_patched in path.parents else paths.host_source


def object_name(path, root):
    return path.relative_to(root).as_posix().replace('/', '__') + '.o'
