"""The compiler's flags for the two kinds of unit: Jet2's game, and Jet2's host layer.

The game's flags are those of the earlier Vita build that reached the title stage (scripts/jet2_vita_build.sh) plus
what Jet2's own build.py passes for behaviour (packing by four, zeroed locals, no vectorising)."""
import config

# The speed switches of the earlier Vita build, for every unit:
#   -munaligned-access, -fomit-frame-pointer   without the first clang builds every load through a pointer of alignment 1
#                                              out of bytes (claude/wt-jet2-game 29fb8630, 7d24907c)
#   -mthumb                                    Thumb-2, as VitaSDK's GCC builds every library; clang's default here is
#                                              ARM mode, whose code is larger for the 32 KB instruction cache (0d263b5a)
#   -fno-math-errno                            sqrtf is VSQRT alone; nothing reads errno after the maths functions
ARM_SPEED = ['-munaligned-access', '-fomit-frame-pointer', '-mthumb', '-fno-math-errno']
TRIPLE = 'armv7a-none-eabi'
# The game's units' triple: with hard floats in the name, the calls ThinLTO's back end makes to the C library (floorf)
# pass floats in VFP registers too, as -mfloat-abi=hard makes the compiler's. The back end does not see that switch.
GAME_TRIPLE = 'armv7a-none-eabihf'


def target(paths, triple=TRIPLE):
    include = paths.sdk / 'arm-vita-eabi' / 'include'
    cxx = sorted((include / 'c++').iterdir(), key=lambda p: [int(n) for n in p.name.split('.')])[-1]
    return [f'--target={triple}', '-mcpu=cortex-a9', '-mfpu=neon', '-mfloat-abi=hard', '-D__vita__',
            f'--sysroot={paths.sdk}/arm-vita-eabi', '-isystem', str(cxx), '-isystem', str(cxx / 'arm-vita-eabi'),
            '-isystem', str(include)]


COMMON = ['-fms-extensions', '-fdeclspec', '-mms-bitfields', '-fno-short-enums', '-femulated-tls',
          '-fsigned-char', '-fwrapv', '-fno-strict-aliasing', '-fno-delete-null-pointer-checks',
          '-fno-strict-float-cast-overflow', '-ffp-contract=off', *ARM_SPEED, '-O2', '-g', '-w', '-ferror-limit=30']


def profile_use(profile):
    """With a sample profile (config.SAMPLE_PROFILE) clang lays the measured paths out first, inlines by measured heat
    and names hot and cold functions' sections .text.hot and .text.unlikely, which ld's script groups. The profile says
    nothing about what the code computes: the floats' rules above stay as they are."""
    return [f'-fprofile-sample-use={profile}'] if profile else []


# The alignment a pointer may be assumed to have, and the rule for it.
# Game units follow the x86 ABI's habits: the game's structures are packed to four (and some pointers are not even
# that), so no access may assume more than one byte; with -munaligned-access that is still a single load.
# Host, platform and port units are modern C++ with natural layouts and include no game header, so they need neither
# -fpack-struct nor alignment 1. With alignment 1 clang cannot prove a std::atomic<int> member aligned and calls
# libatomic instead of LDREX/STREX. Four is the most any 32-bit access needs, and what the game's memory they read
# (vertex, texture and audio data, on dword boundaries as D3D8 and DSOUND require) provides.
GAME_ALIGN = '-fmax-type-align=1'
HOST_ALIGN = '-fmax-type-align=4'


def game(paths):
    """Flags shared by C and C++ game units (the language standard is added per suffix in compile.py)."""
    return [*target(paths, GAME_TRIPLE), '-D_XBOX', *COMMON, GAME_ALIGN,
            '-fshort-wchar',                     # wchar_t is 16 bits to the game's structures
            '-fpack-struct=4',                   # Jet2's /Zp4, for every game unit
            *config.EXTRA_GAME_FLAGS, *profile_use(config.SAMPLE_PROFILE),
            '-fno-strict-return', '-ftrivial-auto-var-init=zero', '-fno-vectorize', '-fno-slp-vectorize',   # Jet2's
            # Jet2's too: what the 2002 compiler took (clang 18 makes some of these errors even under -w)
            '-Wno-incompatible-pointer-types', '-Wno-implicit-function-declaration', '-Wno-int-conversion',
            '-include', str(config.PORT / 'include' / 'posix.h'),
            '-include', str(paths.jet2 / 'x64' / 'include' / 'ptr32.h'),
            f'-I{config.PORT / "include"}', f'-I{paths.jet2 / "x64" / "include"}', f'-I{paths.source}',
            '-idirafter', str(config.VITA / 'include'), '-idirafter', str(paths.xdk_copy)]


def host(paths):
    """Jet2's host units, compiled as C++ with the system's 32-bit wchar_t, as on Jet2's other systems."""
    version = (paths.jet2 / 'VERSION').read_text().strip()
    platform = config.PORT / 'platform' / 'include'
    return [*target(paths), *COMMON, HOST_ALIGN, *profile_use(config.SAMPLE_PROFILE),
            '-std=gnu++20', '-DNOMINMAX', f'-DJET2_VERSION="{version}"',
            # the online world's server and Discord's application, empty: there is no .local/online.txt
            '-DMOTHER_SERVER=""', '-DMOTHER_KEY=""', '-DDISCORD_APP=""',
            # newlib's malloc.h must come after stdlib.h (see include/posix.h); __rdtsc is not included by the host
            '-include', 'stdlib.h', '-include', str(config.PORT / 'include' / 'intrin.h'),
            f'-I{config.PORT / "include"}',
            # the Vita's <windows.h> stands before Jet2's POSIX one
            *([f'-I{platform}'] if platform.is_dir() else []),
            f'-I{paths.host_source / "posix"}',
            # the edited copies (gpu.h, xd3d.h) stand before the clone's
            f'-I{paths.host_patched}', f'-I{paths.host_source}',
            f'-I{paths.out / "calls"}']   # waiting_names.h, generated (calls_step.prepare)


def platform(paths):
    """The platform layer's units: its own <windows.h> and nothing forced in."""
    root = config.PORT / 'platform'
    # newlib's stdlib.h must come before its malloc.h, which os_vita.cpp includes first: clang (not GCC) refuses the
    # other order (see include/posix.h)
    return [*target(paths), *COMMON, HOST_ALIGN, '-std=gnu++17', '-include', 'stdlib.h', f'-I{root / "include"}',
            f'-I{root / "src"}']
