"""jet2/port/game/maths_patches.py (M44): each rewrite of the game's small maths beside the game's own code. The game's
functions come from the shadow tree as the build makes it, once with this list's edits undone; the maths they call come
from jet2/port/engine. Both run on the same numbers, with each switch on and off."""
import os
import runpy
import subprocess
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from test_game_patches import JET2, PORT, function_text, shadow_text

PATCHES = runpy.run_path(str(PORT / 'game' / 'maths_patches.py'))


def without_edits(rel):
    """<rel> as the shadow tree would have it without this list."""
    text = shadow_text(rel)
    for name, old, new, count, why in PATCHES['GAME_EDITS']:
        if name == rel:
            assert text.count(new) == count, f'{rel}: the edit is not there: {why}'
            text = text.replace(new, old)
    return text


def built_and_run(name, sources, harness):
    """Writes the sources and the harness into a folder of their own under ~/.cache, builds them with the address and
    undefined-behaviour checks and runs the harness; raises when it fails."""
    cache = Path.home() / '.cache'
    cache.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(prefix=f'jet2-{name}-', dir=cache) as folder:
        out = Path(folder)
        for file, text in sources.items():
            (out / file).write_bytes(text.encode('latin-1'))
        (out / 'harness.cpp').write_text(harness)
        subprocess.run(['g++', '-std=c++17', '-O2', '-ffp-contract=off', '-fpermissive', '-w',
                        '-fsanitize=address,undefined', '-fno-sanitize-recover=all', '-I', str(out),
                        '-I', str(PORT / 'game'), str(out / 'harness.cpp'), '-o', str(out / 'harness')], check=True)
        subprocess.run([str(out / 'harness')], check=True, env={**os.environ, 'ASAN_OPTIONS': 'detect_leaks=0'})


# ---- the volume test ----

VOLUME_HARNESS = r'''
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#define __fastcall
typedef int BOOL;
typedef unsigned UINT;
#define TRUE 1
#define FALSE 0
struct D3DVECTOR { float x, y, z; };
static int s_on;
extern "C" int jet2_m44_volume_on(void) { return s_on; }
#include "maths.inc"
namespace patched {
#include "patched.inc"
}
namespace original {
#include "original.inc"
}

static std::mt19937 s_random(44);
static float bits(uint32_t x) { float f; memcpy(&f, &x, 4); return f; }
// Every kind of float: ordinary positions and normals, values whose products are too small for a float, the edges of
// the range, infinities, NaNs and anything at all.
static float any() {
    static const float edges[] = {0.0f, -0.0f, 1.0f, -1.0f, 1e-30f, -1e-30f, 1e-40f, -1e-40f, 1e30f, -1e30f,
                                  3.4e38f, -3.4e38f, INFINITY, -INFINITY, NAN, 0.1f, -0.1f};
    const unsigned kind = s_random() % 16;
    if (kind < 8) return (float)((int)(s_random() % 4001) - 2000) * 0.125f;   // grid values: many sums are exactly 0
    if (kind < 12) return ((int)(s_random() % 2000001) - 1000000) * 0.00137f;
    if (kind < 15) return edges[s_random() % (sizeof edges / sizeof *edges)];
    return bits(s_random());
}

int main() {
    unsigned inside = 0, boxed = 0, tiny = 0;
    for (int run = 0; run < 2000000; run++) {
        D3DVECTOR ref, volume[12];
        const bool ordinary = run % 2 == 0;
        float * r = &ref.x;
        float * v = &volume[0].x;
        for (int i = 0; i < 3; i++) r[i] = ordinary ? (float)((int)(s_random() % 64) - 32) : any();
        for (int i = 0; i < 36; i++) v[i] = ordinary ? (float)((int)(s_random() % 64) - 32) : any();
        if (run % 4 == 0)   // a box around ref, so that all six planes are asked
            for (int i = 0; i < 6; i++) {
                D3DVECTOR normal = {0, 0, 0};
                (&normal.x)[i / 2] = (i % 2) ? -1.0f : 1.0f;
                volume[6 + i] = normal;
                volume[i] = ref;
                (&volume[i].x)[i / 2] += (i % 2) ? -(float)(s_random() % 3) : (float)(s_random() % 3);
            }
        if (run % 64 == 1) {   // a sum below what a float holds: negative as a double, zero as a float
            ref = {0, 0, 0};
            for (int i = 0; i < 6; i++) volume[i] = {1e-30f, 0, 0}, volume[6 + i] = {-1e-30f, 0, 0};
            tiny++;
        }
        const BOOL want = original::someVecsDirectionCheck(&ref, volume);
        for (s_on = 0; s_on < 2; s_on++) {
            const BOOL got = patched::someVecsDirectionCheck(&ref, volume);
            if (got != want) {
                printf("run %d, switch %d: %d, the game says %d\n", run, s_on, got, want);
                return 1;
            }
        }
        inside += want;
        if (run % 4 == 0 && want) boxed++;
    }
    if (inside < 100000 || boxed < 10000 || tiny < 1000) { printf("too few of a kind: %u %u %u\n", inside, boxed, tiny); return 1; }
    printf("volume test: 2000000 volumes as the game's, %u inside\n", inside);
    return 0;
}
'''


def check_volume():
    helpers = PATCHES['HELPERS']
    signature = 'BOOL someVecsDirectionCheck(D3DVECTOR * ref, D3DVECTOR * volume) {'
    patched, original = function_text(shadow_text(helpers), signature), function_text(without_edits(helpers), signature)
    assert 'jet2_inside_volume' in patched and 'jet2' not in original
    engine = (PORT / 'engine' / 'MMath.cpp').read_text()
    maths = [function_text(engine, 'void __fastcall vDiff(D3DVECTOR * out, D3DVECTOR * u, D3DVECTOR * v) {'),
             function_text(engine, 'float __fastcall vDot(D3DVECTOR * u, D3DVECTOR * v) {')]
    built_and_run('m44-volume', {'maths.inc': '\n'.join(maths),
                                 'patched.inc': '#include "volume_inside.h"\n' + patched,
                                 'original.inc': original}, VOLUME_HARNESS)


# ---- the seen regions ----

SEEN_HARNESS = r'''
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <random>
#include <set>
typedef unsigned UINT;
typedef uint32_t DWORD;   // 32 bits on the Vita
struct StageVisual { UINT visibleCount; };
struct StageVisuals { UINT count; struct { void * p; } regions; };
struct CStageRegions { StageVisuals * visuals; DWORD visible[8]; };
static int s_on;
extern "C" int jet2_m44_seen_on(void) { return s_on; }
namespace patched {
#include "patched.inc"
}
namespace original {
#include "original.inc"
}

int main() {
    std::set<std::pair<unsigned, unsigned>> stages;   // (regions, listed) of the table's stages
    for (const auto & entry : original::s_seen) stages.insert({entry.regions, entry.listed});
    static StageVisual regions[65536];
    std::mt19937 random(44);
    unsigned marked = 0, asked = 0;
    auto check = [&](unsigned count, unsigned listed, unsigned r) {
        // the lists' lengths add up to listed
        unsigned left = listed;
        for (unsigned n = 0; n < count; n++) {
            regions[n].visibleCount = n + 1 == count ? left : random() % (left + 1);
            left -= regions[n].visibleCount;
        }
        StageVisuals visuals = {count, {regions}};
        CStageRegions before = {&visuals, {}};
        for (DWORD & word : before.visible) word = run_of(random);
        CStageRegions want = before;
        original::MarkSeen(&want, r);
        for (s_on = 0; s_on < 2; s_on++) {
            CStageRegions got = before;
            patched::MarkSeen(&got, r);
            if (memcmp(got.visible, want.visible, sizeof got.visible) != 0) {
                printf("regions %u, listed %u, r %u, switch %d: other bits\n", count, listed, r, s_on);
                exit(1);
            }
        }
        asked++;
        marked += memcmp(want.visible, before.visible, sizeof want.visible) != 0;
    };
    for (const auto & stage : stages) {
        for (unsigned r = 0; r < 70; r++) check(stage.first, stage.second, r);
        check(stage.first, stage.second, 255);
        check(stage.first, stage.second, 256);
        check(stage.first, stage.second, 300);
        check(stage.first, stage.second + 1, 4);
        check(stage.first + 1, stage.second, 4);
    }
    if (marked < 200) { printf("only %u of %u marked anything\n", marked, asked); return 1; }
    printf("seen regions: %u asks as the game's, %u of them marking, %zu stages\n", asked, marked, stages.size());
    return 0;
}
'''


def check_seen():
    stage = PATCHES['STAGE']

    def part(text):
        start = text.index('static const struct { unsigned char regions; unsigned short listed; unsigned char from, seen; } s_seen[]')
        return text[start:text.index('\nvoid CStageRegions::UpdateVisibleRegions', start)]

    patched, original = part(shadow_text(stage)), part(without_edits(stage))
    assert 'jet2_mark_seen' in patched and 'jet2' not in original
    include = f'#include "{PATCHES["SEEN"]}"'
    table = JET2 / 'src' / 'JSRF' / 'Files' / 'SeenRegions.inc'
    if not table.is_file():
        table = JET2 / 'Jet2Decomp' / 'src' / 'JSRF' / 'Files' / 'SeenRegions.inc'
    text = shadow_text(stage)
    assert include in text, 'the header is not included'
    built_and_run('m44-seen', {'SeenRegions.inc': table.read_bytes().decode('latin-1'),
                               'patched.inc': '#include "seen_index.h"\n' + patched, 'original.inc': original},
                  SEEN_HARNESS.replace('run_of(random)', 'random() & random() & random()'))


if __name__ == '__main__':
    check_volume()
    check_seen()
