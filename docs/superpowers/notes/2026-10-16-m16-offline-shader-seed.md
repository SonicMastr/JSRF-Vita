# M16: the Vita's shader cache, prepared offline

The production Vita build (plain repository, `scripts/build_vitagl.sh production` archive
`e0b9f4a514f1185a50df9764bea33f44669cb7bb0761162b1d0a4463fbbfc6da`, default cache folder
`ux0:data/jsrf/shaders`, empty tag) compiled its GLES2 programs on the device from an empty cache. The stage-B
runs of 2026-10-16 (`Desktop/jsrf-razor/JSRF-stageb-{cold,warm}-20261016/game-final.log`) show what that costs:
the generic combiner pair `d106fd8a897bca07` took 300.8 s at renderer start (log 17513 to 318273 ms), the
gameplay NV2A pair `e08c02ede29b27a1` stalled the renderer 34.8 s and the game's own fatal path followed, and in
the warm run the NV2A pair `d1687c3b0662ffcb` compiled for 205 s until the 64 MiB newlib heap failed. The tools
in `tools/shaderseed/` (README "Preparing the Vita's shader cache offline") write the cache's records on the PC.
This note records the formats they rely on and how each was checked. Identities, programs and records are the
game's shaders in another form: they stay outside the repository (AGENTS rule 3); only keys and hashes appear here.

## Keys, identities and the driver string

A record's file name is FNV-1a 64 of `driver`, one NUL byte and `identity` (`program_cache_key`). For the
production build the driver string is
`vitaGL program format v1 e0b9f4a5…fbc6da shark O1 fastmath=1 fastprecision=0 fastint=1`: the archive SHA-256,
then `vita_compiler_identity` of `vita_compiler.h`'s settings (vitashark.h numbers `SHARK_OPT_SAFE` 1), and no tag.
The identity (`shader_plan_identity`) is the header `JSRF GLES2 program v2 pair semantics\nbindings\n`, the line
`strict NV2A vertex fastmath=0 fastprecision=0` for a strict NV2A pair, one `<index> <name>` line per attribute
binding in order, then `vertex <length>\n<source>fragment <length>\n<source>`: the exact GLSL text. Nothing in it
depends on the driver or the platform: `DriverTraits` changes no source text, and the build options that do
(`JSRF_GLES2_NONDEPENDENT_READS`, `JSRF_GLES2_FAST_VERTEX_LOWERING`) were OFF on the PC and in stage B alike. Since 2026-10-17 the Vita build has `JSRF_FAST_VERTEX_LOWERING` ON, which adds a bounded twin for NV2A vertex programs: a production seed is collected from a PC host built with it ON and staged into `ux0:data/jsrf/shaders-fvl` (see [the default switch](2026-10-17-fvl-default.md)).

Checked two ways. Codex's retained records and warm-up plans (31,701 files under the profile folder and
`Desktop/jsrf-razor`) carry 141 distinct identities in the current format; under the production driver nine of
them have exactly the nine keys stage B logged. A PC run of the same input route (`jsrf.exe --renderer gles2
--gpu-vertices --shader-identities`, `fast-route213.txt`, 240 s) wrote 34 identities whose keys include all nine.
Renaming a record to another key stays invalid: the record holds its driver and identity, and the decoder compares
both.

## The binary: vitaGL's serializer, rebuilt

vitaGL ed51b21 `glGetProgramBinary` writes the highest bound attribute index, 16 `SceGxmVertexAttribute` records
(8 bytes; only the register index is ever set, other fields 0, unused slots `0xDEAD` from `glCreateProgram`), then
each stage as a byte length, the matrix-uniform count, those uniforms' GXP parameter indices and the GXP. The
registers come from `set_default_attrib_binding` at `glAttachShader` in shader-pair mode (attribute parameters in
table order take slots 0, 1, ...) followed by `link()`'s ordered `glBindAttribLocation` calls (a name the program
lacks is skipped; a slot already holding the register takes the bound slot's old value). The matrix list is the
compiler's MATRIX-class uniforms; every device record lists them in parameter-table order, which is also the GLSL
declaration order. `seedlib.assemble_binary` rebuilds exactly that: from each device record's own two GXPs and its
identity's bindings it reproduces all 106 current-format device records byte for byte.

## The compiler: SDK 3.5 build 13276 against the device's build 13225

The PC has only the PSP2 SDK's `psp2cgc` (`F:/PSP2SDK/sdk/host_tools/bin/psp2cgc.exe`, SHA-256 `dae6c92b…4e27`).
The device's SDBs (association builds) give vitaShaRK's options: CgFX, warning level 0, O1, fast math off only for a
strict NV2A vertex stage, fast precision off, fast int on. The tool passes `-O1 -fx -W0 -bestprecision
-fastmath|-nofastmath` (`-bestprecision` resets fast math, so it comes first) and checks the SDB's effective options,
source and GUIDs. Compiling every pair that also has a device record (`prepare --compile-all`):

| Part | PC against device |
|---|---|
| attribute prefix, matrix lists | identical, all 106 |
| GXP header | always differs in byte 6, the binary and source GUIDs (bytes 12-19) and a build stamp at 108 (`0x3A90` device, `0x3DC0` PC) |
| non-strict stages | otherwise identical, except the generic combiner fragment (34,388 bytes): two instructions in the other order |
| strict NV2A vertex stages | otherwise identical in 53 of 76; in 23 the PC program has one more instruction (8 bytes) |

Five other option spellings (without `-bestprecision`, `-W0` or CgFX, with an explicit `-fastint`) give the same PC program, so the difference is the compiler build. PC records
are valid (the device imported Codex's PC-compiled O1 records in run 273 and ran past the formerly missing strict pair on one in run 293) but not byte-equal
to what the device would write.

## Re-keying device records

A record's binary does not depend on the archive: for each of the 106 identities with device records, every
retained runtime-driver record (no tag, compiler stamp `0x3A90`) holds the same binary, across as many as eight
archives (`11e733b5` VitaSDK's, `adba70e4`, `7f118305`, `2cfcb43d` and four other speedhack builds); none disagree.
`prepare --reuse-from` therefore re-keys a device record only when it comes from an archive named with
`--reuse-archive` (the ed51b21 `razor-gpu` `7f118305` and `razor-cpu` `2cfcb43d` builds, which share the production
archive's translator and serializer sources and the same VitaSDK vitaShaRK), carries the device stamp, agrees with
every other allowed record, and is exactly vitaGL's serialization of its own programs. Association-build records
(tagged drivers, vitaShaRK `df24065`) are never reused: for `9b9fcb75f02d214d` the association build's program
differs from the runtime one in its GUID bytes (12-19), so how vitaShaRK calls the compiler shows in the bytes. The final proof is a record the production build wrote itself; see Device steps.

## The translator

`build_translator.py` compiles vitaGL ed51b21's `glsl_utils.c` and preprocessor unchanged (their SHA-256 are pinned
and equal the production checkout's) with `-DSKIP_ERROR_HANDLING`, the only production define those files read.
The driver translates vertex then fragment in shader-pair mode, as `glCompileShader` does. For Codex's pair 20 it
writes Cg byte-identical to the compiler input the device's own SDBs recorded (15,534 and 8,799 bytes).

## The seed of 2026-10-16

Identities: 42 from PC runs of `fast-route213.txt` (240 s and 900 s), `new_game.txt`, `save_game.txt` and
`none.txt` (600 s each; all 42 already in Codex's corpus), plus the corpus's other 99. Records: 141 (106 re-keyed
device records, 35 PC-compiled, 3.59 MB) in `<profile>/shaderseed/seed-e0b9f4a5`, with
`seed-e0b9f4a5.manifest.json`. `shaderseed.py check` and `check_records` (the device's decoder built for the PC)
accept all 141 for the production driver and reject all 141 for another archive's. The route's NV2A pairs include
two the PC compiler needs 160 s and 181 s for (vertex programs of 45,444 and 47,104 bytes); `d1687c3b0662ffcb`
takes 24 s on the PC. The generic combiner pair is re-keyed from the device (record 66,123 bytes, fragment program
34,388 bytes); the PC compiles its fragment in about 13 s, the device in 300 s.

Coverage is what was collected: the early game and the scripted route. A pair no run reached still compiles on the
device when first drawn.

## On the device (2026-10-17)

The fetched stage-B records compared as predicted: the seven re-keyed records byte-identical, `e08c02ede29b27a1`
different only in its programs. With the seed staged (133 copied, 8 kept), the production stage-B build logged 35
`shader cache: hit` lines on `fast-route213.txt`, no miss and no compile; the renderer started in 11 s instead of
315 s and no fatal error followed (`Desktop/jsrf-razor/JSRF-stageb-seeded-20261017/game-final.log`). The fetched
production record of `e08c02ede29b27a1` is now itself reused, so the plain seed holds 107 device records.

The seeded run was slower on the GPU than Stage A (`JSRF-bisect-stagea-reboot-20261017`): warmed gameplay median
27.71 against 34.22 fps, intro 51.2 against 59.4. Stage A's other differences are the Razor archive `2cfcb43d` and
the legacy namespace `ux0:data/jsrf/shaders-assoc-df24065` (tag `offlineNv=qualifiedO3-runtimeO1
offlineFragment=qualifiedO3-runtimeO1 vitaShaRK=df24065… archive=61744515… shader-association=ON`). Its 35 hits are
the same 35 identities. Comparing their retained legacy records with the seed's, apart from compiler stamps:
every vertex program and attribute prefix is the same O1 code, the strict NV2A pairs included (the tag's
`offlineNv=qualifiedO3` describes no route program); the fragment programs of the eight direct stage pairs
(`9b9fcb75f02d214d`, the generic stage program, and seven specialized ones) are Codex's O3 programs, against the
seed's device O1; every other fragment is O1 in both. The generic combiner fragment is O1 in both.

## O3 fragment programs

How Codex qualified them (`2026-10-14-m16-offline-fragments.md`, `shader-audit385-v1`): the same Cg the device's
translator writes, compiled by the same `psp2cgc` with options that differ only in the optimization level, no
diagnostic, and a program whose parameter dictionary (names, order, the 12 metadata bytes of each record) and fragment
inputs equal the O1 program's, with no matrix uniform. Pixel equality and per-draw timing were never qualified; the
programs ran on the device in GPU184, CPU185 and the Stage A runs. `seedlib.interface_differences` is that check made
mechanical: the parameter dictionary, the program, buffer and texture-unit flags (header words 20 to 35) and the
varyings block. It passes exactly Codex's 14 qualified fragments and refuses the generic combiner (flags and dictionary
differ), as Codex did.

It transfers to the production driver: the production translator's fragment Cg for 34 of the 35 route pairs (all
but `b56b66a6657dd07c`) is byte-identical to an input Codex compiled at O3, the compiler is the same file
(`dae6c92b…4e27`), and the O3 programs are Codex's apart from GUID bytes. One of those 34 is the generic combiner,
refused as before; `b56b66a6657dd07c`'s fragment is the one qualified O3 program with no Codex precedent (28 to 20
estimated cycles). Static `psp2shaderperf` estimates for the route (cycles, O1 to O3): generic stage program
260.5 to 139.5; the two costly projected combiners 79 to 55 and 71 to 50; the other direct and NV2A fragments 19-28
to 13-20; the present pair 0 to 0. These are static estimates, not measured GPU time.

`shaderseed.py prepare --fragment-optimization 3 --tag offlineFragment=qualifiedO3-runtimeO1` writes such a seed
under the tagged driver (spec M16-D15): 141 records, 139 with an O3 fragment (105 on re-keyed device records, 34 on PC
records), 3.8 MB, in `<profile>/shaderseed/seed-e0b9f4a5-o3f`. It goes further than Stage A: Stage A had O3 fragments
for the eight direct pairs only, this seed for every qualified fragment, the 26 NV2A pairs' included. Output
equivalence is not established by any of this. The device check that would establish it: two `--deterministic` runs
of the same input with `--probe-frames` and `--probe-dir`, one per seed, whose probe images must be byte-identical.

Both seeds are reproducible: psp2cgc derives the source GUID from the source file name as given, so the tool
compiles bare names inside a work folder named by the identity, and a fresh work folder gives byte-identical records.

## The O3 seed on the device (2026-10-17)

Two production Stage B builds (archive `e0b9f4a5`, Razor off) that differ only in the cache strings: the plain seed
(empty tag, `ux0:data/jsrf/shaders`) and the O3 seed (`JSRF_VITA_SHADER_CACHE_TAG="offlineFragment=qualifiedO3-runtimeO1"`,
`JSRF_VITA_SHADER_CACHE_DIR="ux0:data/jsrf/shaders-o3f"`). Every run logged 35 of 35 hits in its own folder, no miss
and no compile; 34 of the 35 records carry an O3 fragment (the generic combiner `d106fd8a897bca07` stays O1).

Speed on fast-route213 after a devkit reboot (median fps, frames 1681-2941 / 121-1111): plain seed 27.71 / 51.2;
O3 seed 34.96 / 59.95. Stage A (the repository with the Codex Razor archive and the legacy namespace, whose eight
direct pairs had O3 fragments) measured 34.22 / 59.4.

Output equivalence, on the device: deterministic runs (`--deterministic --unpaced --run-for 100`, the same snapshot
and input, `--renderer gles2 --gpu-vertices`) with `--probe-frames` and `--probe-dir host0:...`, compared as whole BMP
files and decoded pixels. Two runs of the same build are byte-identical (119 of 119 frames), so the method resolves a
single pixel. O1 against O3: 119 of 119 frames (every 50th, 50-5950) and 161 of 161 frames (denser over the title
and the garage load, 25-5975) byte-identical, 0 differing pixels, over the logos, the warning, the title and attract
demo and 100 virtual seconds of garage gameplay. The qualified O3 fragments draw what the O1 programs draw on this
route.

Probe images written to `ux0:` take about 9 s each on the Vita (`SDL_SaveBMP`); in deterministic mode that trips
the 10 s token watchdog (exit 4, "token held by thread 8 for 10 s"), and in normal runs it shows as "render: execute
took ~9000 ms" at the probe frame. Write deterministic probes to `host0:` (about 1.6 s each).
