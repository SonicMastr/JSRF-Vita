"""Where the Jet2 port build reads from and writes to, and the guard that keeps it out of the sources."""
import os
import re
import sys
from pathlib import Path

REPO = Path(__file__).resolve().parents[3]
PORT = REPO / 'jet2' / 'port'
# Modules of further host file changes, applied in this order after edits.HOST_EDITS (edits.patch_list_edits).
PATCH_LISTS = [PORT / 'gxm' / 'device_patches.py', PORT / 'device' / 'device_patches.py',
               PORT / 'audio' / 'sound_patches.py', PORT / 'audio' / 'link_patches.py',
               PORT / 'audio' / 'listener_patches.py', PORT / 'audio' / 'mixer_patches.py',
               PORT / 'game' / 'game_patches.py', PORT / 'game' / 'menu_patches.py',
               PORT / 'game' / 'maths_patches.py',
               PORT / 'game' / 'cars_patches.py', PORT / 'game' / 'people_patches.py',
               PORT / 'game' / 'bone_patches.py', PORT / 'game' / 'stage_patches.py',
               PORT / 'game' / 'object_patches.py', PORT / 'game' / 'collision_patches.py',
               PORT / 'game' / 'stage_list_patches.py', PORT / 'game' / 'mesh_patches.py',
               PORT / 'game' / 'place_patches.py', PORT / 'game' / 'file_patches.py',
               PORT / 'game' / 'particle_batch_patches.py',
               PORT / 'input' / 'input_patches.py', PORT / 'profile' / 'timer_patches.py',
               PORT / 'calls' / 'calls_patches.py']   # last: some of its anchors are text the lists above bring in
# Cross-unit inlining of the game's units (thinlto.py). JET2_LTO=0 builds without it, to compare on the device.
GAME_LTO = os.environ.get('JET2_LTO', '1') != '0'
# Flags added to every game unit, for diagnostic builds (check_waits.py).
EXTRA_GAME_FLAGS = os.environ.get('JET2_GAME_FLAGS', '').split()


def protected(environment, *folders):
    """The folders nothing is written into: these, and the real repository and clone when the build runs from a mirror
    of them (scripts/jet2_port_build.sh)."""
    real = [Path(environment[name]).resolve() for name in ('JET2_REAL_REPO', 'JET2_REAL_CLONE') if environment.get(name)]
    return [*folders, *real]


def inside(path, folders):
    """The first of the folders that path is or lies in, or None."""
    return next((folder for folder in folders if path == folder or folder in path.parents), None)


def file_made_from_the_game(environment, name):
    """The file the variable names, or None when it names none. It is made from the game, so it is never inside the
    repository."""
    given = environment.get(name, '')
    if not given:
        return None
    path = Path(given).resolve()
    if not path.is_file():
        sys.exit(f'jet2 port: {name} {path} is not a file')
    if inside(path, protected(environment, REPO)):
        sys.exit(f'jet2 port: {name} {path} is inside the repository')
    return path


def sample_profile_of(environment):
    """JET2_SAMPLE_PROFILE: a sample profile for clang (tools/razor/sample_profile.py writes one from a Razor CPU
    capture of an earlier build), or None."""
    return file_made_from_the_game(environment, 'JET2_SAMPLE_PROFILE')


def shader_bank_of(environment):
    """JET2_SHADER_BANK: the shader bank for the package (tools/jet2shaders/build_bank.py makes it), or None."""
    path = file_made_from_the_game(environment, 'JET2_SHADER_BANK')
    if path is None:
        return None
    with path.open('rb') as file:
        if file.read(8) != b'JET2GXMB':   # jet2/port/gxm/bank.h
            sys.exit(f'jet2 port: JET2_SHADER_BANK {path} is not a shader bank')
    return path


# The layouts a LiveArea's template may name: a1 to a5 (SDK, LiveArea Specifications, "livearea Tag"), and psmobile, which
# is not in it: this package's own drawn LiveArea has it.
LIVEAREA_STYLES = ('a1', 'a2', 'a3', 'a4', 'a5', 'psmobile')


def livearea_of(environment):
    """JET2_LIVEAREA: a folder whose sce_sys folder has the icon, start-up picture and LiveArea to put into the package
    in place of the drawn ones, or None. Pictures of the game are the game's, so it is never inside the repository."""
    given = environment.get('JET2_LIVEAREA', '')
    if not given:
        return None
    folder = Path(given).resolve()
    if inside(folder, protected(environment, REPO)):
        sys.exit(f'jet2 port: JET2_LIVEAREA {folder} is inside the repository')
    template = 'livearea/contents/template.xml'
    for name in ('icon0.png', template):
        if not (folder / 'sce_sys' / name).is_file():
            sys.exit(f'jet2 port: JET2_LIVEAREA {folder} has no sce_sys/{name}')
    style = re.search(r"""<livearea[^>]*\sstyle\s*=\s*["']([^"']*)""", (folder / 'sce_sys' / template).read_text('utf-8-sig'))
    if not style or style[1] not in LIVEAREA_STYLES:
        sys.exit(f'jet2 port: the style of {template} in JET2_LIVEAREA is {style[1] if style else "missing"}, '
                 f'not one of {", ".join(LIVEAREA_STYLES)}')
    return folder


# The game's, the host's and the port's units are compiled with it (flags.profile_use); its bytes are part of every
# unit's identity (compiler.tools_of).
SAMPLE_PROFILE = sample_profile_of(os.environ)


def environment_path(name, default=None):
    value = os.environ.get(name, default)
    if not value:
        sys.exit(f'jet2 port: set {name}')
    return Path(value).resolve()


class Paths:
    def __init__(self):
        self.jet2 = environment_path('JET2')
        self.xdk = environment_path('XDK_INCLUDE', str(self.jet2.parent / 'xdk' / 'include'))
        self.sdk = environment_path('VITASDK', '/usr/local/vitasdk')
        self.out = environment_path('JET2_PORT_BUILD', str(Path.home() / '.cache' / 'jet2-port'))
        self.shader_bank = shader_bank_of(os.environ)
        self.livearea = livearea_of(os.environ)
        self.jobs = max(1, int(os.environ.get('JET2_JOBS') or (os.cpu_count() or 8) - 4))   # some left for the rest
        source = inside(self.out, protected(os.environ, REPO, self.jet2))
        if source:
            sys.exit(f'jet2 port: the output folder {self.out} must not be inside {source}')
        if not (self.jet2 / 'build.py').is_file() or not (self.jet2 / 'Jet2Decomp' / 'src').is_dir():
            sys.exit(f'jet2 port: {self.jet2} is not a Jet2 clone with its Jet2Decomp submodule')
        if not (self.sdk / 'bin' / 'arm-vita-eabi-g++').is_file():
            sys.exit(f'jet2 port: VitaSDK is not at {self.sdk}')

        self.source = self.out / 'src'         # the patched shadow of Jet2's game source
        self.host_source = self.jet2 / 'host'  # read where it is
        self.host_patched = self.out / 'host_patched'   # the few host files that are edited (edits.HOST_EDITS)
        self.xdk_copy = self.out / 'xdk'
        self.objects = self.out / 'obj'
        self.logs = self.out / 'log'
        self.link = self.out / 'link'
        for folder in (self.source, self.objects / 'game', self.objects / 'host', self.logs, self.link):
            folder.mkdir(parents=True, exist_ok=True)

    def tool(self, name):
        return str(self.sdk / 'bin' / f'arm-vita-eabi-{name}')
