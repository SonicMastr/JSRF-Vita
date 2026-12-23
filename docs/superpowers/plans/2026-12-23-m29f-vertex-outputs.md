# M29f Vertex Outputs Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or
> superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** A vertex program writes only the outputs, and only the components, that the pixel program it is drawn with reads (finding S5 of the audit).

**Architecture:** The translator works out what each pixel program reads and compiles it with exactly those inputs, so a wrong answer cannot compile. That answer, one 16-bit word, is stored in the pixel program's bank entry. A vertex source is compiled once whole, as today, and once more for each word a device run asked for (the device records the pairs it drew without one in the miss file); the bank keys those by the word. At a draw the program cache looks the pixel program's word up among the vertex program's variants and takes the whole program when there is none. The frame compare's second drawing takes whole vertex programs, so one shot frame shows both.

**Tech Stack:** Python 3 (translator, bank builder, unittest), psp2cgc and psp2shaderperf 3.5 (Windows), C++17 with doctest (WSL), VitaSDK GCC (Vita compile check).

**Spec:** `docs/superpowers/notes/2026-12-22-m29-performance-audit.md`, finding S5.

## Global Constraints

- Jet2 (`C:\Users\jaylo\jsrf-ref\Jet2`) is never modified. It has no licence file: nothing of it is copied into our repository, also not into an ignored folder.
- Never commit game data, generated shader sources, a shader bank, a wanted list from a device, a screenshot, a log or a build output. Bank folders and the wanted list live outside the repository.
- Every change here is exact: the picture does not change. A change that is not exact is not part of this plan.
- Every libgxm and shader fact comes from the SDK reference, `C:\Users\jaylo\.claude\skills\vita-sdk-reference\references\Graphics_Internals_Guide.md`, by line, cited in a comment at the code that relies on it. Grep it; do not answer from memory. The lines this plan rests on: 1063-1075 (output semantics decide the parameter buffer's packing; a TEXCOORD takes 2, 3 or 4 coefficients), 848 (a fragment program may be created without a vertex program when every vertex program used with it writes a contiguous TEXCOORD range from TEXCOORD0), 789 (register each compiled program exactly once).
- Translator and builder tests are written by hand, never copied from a generated or a game shader (AGENTS rule 3).
- No compiler option changes. No change to what a program computes for an output that is kept.
- Code is readable: descriptive names, small functions, a comment for anything not obvious that says what and why and cites its source. Follow the style of the file being changed. LF line endings. Builds and tests are warning-free.
- Commits: one logical change each; `git -c user.email="jaylon@kobo.io" -c diff.ignoreSubmodules=all commit`; never `git add -A`; the message ends with `Co-Authored-By: Claude Sonnet 5.6 <noreply@anthropic.com>`. Never `git stash`, push or amend.
- Only the main session uses the devkit. WSL: one heavy build at a time, at most 8 jobs. No install, no download, no advisor, no subagents.

---

## The outputs word

One `uint16_t`, the same in the translator, the bank file and the device. It says which vertex outputs exist and how wide.

| bits | meaning |
|---|---|
| 0-1, 2-3, 4-5, 6-7 | TEXCOORD0, 1, 2, 3: 0 not there, 1 two components, 2 three, 3 four |
| 8 | the fog coordinate |
| 9 | COLOR0 |
| 10 | COLOR1 |

`0x07FF` is everything: the whole program, as every vertex program is today.

Two words are derived for a pixel program:

- **what it reads**: per input, the widest component any use reads. `(i.t0).xy` reads two components of t0, a use with no swizzle reads four, `i.fog`, `i.d0`, `i.d1` set their bits.
- **what its vertex program must write** (`closed`): what it reads, with every texture coordinate below the highest one that is read present at two components at least, and, while the fog coordinate is TEXCOORD4, all four present at two components at least when the fog is read. This is guide line 848: fragment programs are created without a vertex program (`programs_vita.cpp`, `create_fragment_program`), so a vertex program's TEXCOORDs must be one range from TEXCOORD0. `gxmbank.check_texcoord_contiguity` already refuses a vertex program that breaks it.

The closed word is what the bank stores in a pixel entry and what keys a vertex variant. Only the builder computes it; the device compares words and never derives one.

## File structure

No file is created. Changed:

| File | What changes |
|---|---|
| `tools/jet2shaders/translate.py` | the outputs word; `pixel_inputs`, `rule_pixel_inputs` (task 1); `rule_vertex_outputs`, `translate(..., outputs=)` (task 2) |
| `tools/jet2shaders/build_bank.py` | want records and `--wanted` (task 3); output variants, the word in the manifest and the bank, format 2 (task 3) |
| `tools/jet2shaders/tests/test_translate.py`, `test_build_bank.py` | tests |
| `jet2/port/gxm/bank.{h,cpp}` | format 2, `BankProgram::outputs`, `find` with a word, `LookupLog::want` (task 4) |
| `jet2/port/gxm/programs.{h,cpp}` | the variant chosen for a pair, `DrawSetup::whole_vertex`, counters (task 5) |
| `jet2/port/gxm/gxm_sink.cpp`, `draw_census.{h,cpp}` | the frame compare's second drawing takes whole vertex programs; the census counts trimmed draws (task 5) |
| `jet2/port/tests/bank/*`, `jet2/port/tests/sink/*` | tests |
| `README.md`, `AGENTS.md` | the wanted list in the bank's build steps (task 6) |

---

### Task 1: What a pixel program reads

**Files:** `tools/jet2shaders/translate.py`, `tools/jet2shaders/tests/test_translate.py`.

**Interfaces produced:**

```python
ALL_OUTPUTS = 0x07FF
FOG_OUTPUT, COLOR0_OUTPUT, COLOR1_OUTPUT = 0x100, 0x200, 0x400

def texcoord_width(outputs, n):        # 0, 2, 3 or 4
def with_texcoord_width(outputs, n, width):
def close_outputs(outputs):            # "what its vertex program must write", above
def pixel_inputs(cg):                  # the word a translated pixel program reads
def rule_pixel_inputs(cg):             # (cg with only those inputs declared, at those widths; the word)
```

`Translation` gains `outputs`: for a pixel program the word it reads, for a vertex program the word it writes.

- [ ] **Step 1: tests first.** Hand-written pixel sources in the dialect the other tests of the file use (a `struct V2P` with `pos`, `d0`, `d1`, `t0` to `t3` as float4 and `fog : TEXCOORD4`, and a `main(V2P i)`). Cases:
  - a program that reads `(i.t0).xy` and `i.d0`: word `0x201`; the struct of the result declares `float4 pos`, `float4 d0` and `float2 t0` and nothing else;
  - `i.t1.xyz` gives width 3, a use with no swizzle (`f(i.t2)`) width 4, `i.t0.w` width 4, `i.t0.y` width 2 (never 1: guide 1075, a TEXCOORD has at least two coefficients);
  - the projective read the generator writes, `Fetch0((i.t0).xy / (i.t0).w * textureScale[0].xy)`, reads four components (x, y and w: the width is the highest component read, not a count);
  - two uses of one input: the wider wins;
  - `i.fog` and `i.d1` set their bits;
  - an input named only in a comment is not read;
  - `pos` (WPOS) is always kept;
  - `close_outputs`: `0x201` stays `0x201`; t2 alone (`0x030`) becomes `0x035`; fog with t0 (`0x101`) becomes `0x155`; `ALL_OUTPUTS` stays;
  - `translate()` of a pixel source returns the word in `.outputs`, and the rule runs for every variant (blur, alpha test, scale switches) on that variant's own text: a variant without blur taps may read less.
- [ ] **Step 2: run them, see them fail** (`python -m unittest tools.jet2shaders.tests.test_translate` from the repository root, or the form the file's header gives).
- [ ] **Step 3: implement.** `pixel_inputs` works on the comment-stripped text of `main` and the functions it calls: every `i.<member>` use, with or without parentheses around it, followed or not by a swizzle of `xyzw`/`rgba`. Anything it cannot class (an input passed whole, a member it does not know) counts as four components: the answer may be too wide, never too narrow. `rule_pixel_inputs` rewrites the `struct V2P` of a pixel program: members not read are removed, a texture coordinate is declared `float2`, `float3` or `float4` by its width. It must leave every use compilable: a use that needs a wider type than declared is a `TranslateError` naming the member (it cannot happen if `pixel_inputs` is right; the compiler is the second check). Apply it in `translate()` for pixel programs after the variant rules and before `rule_position_semantic`, in reference mode too.
- [ ] **Step 4: run the tests, see them pass.**
- [ ] **Step 5: the real compiler.** Add to `RealCompilerTest` of `test_build_bank.py` (it skips without psp2cgc): a hand-written pixel program compiled as written and through `rule_pixel_inputs` gives the same program apart from the header's source hash (bytes 0x10 to 0x13 of the `.gxp`). This is the proof that narrowing the declaration changes nothing in the code; the main session saw it for the title's main program.
- [ ] **Step 6: commit** `jet2 shaders: a pixel program declares the inputs it reads, at the width it reads them`.

### Task 2: A vertex program for a word

**Files:** `tools/jet2shaders/translate.py`, `tools/jet2shaders/tests/test_translate.py`.

**Interfaces produced:** `rule_vertex_outputs(cg, outputs)`; `translate(source, ..., outputs=ALL_OUTPUTS)`: for a vertex source and a word other than `ALL_OUTPUTS` the program writes exactly `close_outputs(outputs)`; `Translation.outputs` is that closed word (`ALL_OUTPUTS` for the whole program). For a pixel source `outputs` must be `ALL_OUTPUTS` (a `TranslateError` otherwise).

What the rule does to a vertex program's text:

- `struct V2P`: `d0`, `d1`, `fog` and each `tN` are removed when their bit or width is 0; a kept `tN` is declared at its width.
- each statement `o.<member> = <expression>;` (several may share a line, as in `o.t0 = oT0; o.t1 = oT1;`) is removed for a removed member, and for a narrowed texture coordinate becomes `o.tN = (<expression>).xy;` or `.xyz`. Nothing else of the program changes: the compiler removes what only fed a removed output.
- any other use of `o.<member>` for those members (a read, a swizzled write, a compound assignment) is a `TranslateError`: the generator writes none today (1594 writes in the 397 vertex sources of the title's set are all of the plain form), and a new shape must be noticed, not guessed.
- `o.pos` is never touched.

- [ ] **Step 1: tests first**, on hand-written vertex sources:
  - word `0x605` (t0 and t1 at two components, both colours): the struct has `pos`, `d0`, `d1`, `float2 t0`, `float2 t1`; `o.t2`, `o.t3` and `o.fog` statements are gone; `o.t0 = (expr).xy;`;
  - word `0x030` (t2 alone, four components): t0 and t1 are written at two components (closed), t2 at four, t3 and fog gone;
  - a word with the fog: all four texture coordinates stay, the unread ones at two components;
  - a word without COLOR1: `o.d1 = ...;` is gone;
  - two statements on one line are each handled;
  - an expression with parentheses, commas and a nested call keeps its text inside `(...)`;
  - `o.t0.xy = ...` and `x = o.t1` raise `TranslateError`;
  - `ALL_OUTPUTS` returns the text unchanged;
  - `translate(pixel source, outputs=0x605)` raises.
- [ ] **Step 2: run, see them fail. Step 3: implement. Step 4: run, see them pass.**
- [ ] **Step 5: the real compiler.** In `RealCompilerTest`: the hand-written vertex program of that class through `outputs=0x605` compiles, passes `gxmbank.check_texcoord_contiguity`, reports parallel mode, and costs no more cycles than the whole one.
- [ ] **Step 6: commit** `jet2 shaders: a vertex program compiled for the outputs a pixel program reads`.

### Task 3: The bank holds the words and the variants

**Files:** `tools/jet2shaders/build_bank.py`, `tools/jet2shaders/tests/test_build_bank.py`, `jet2/port/gxm/bank.h` (the format comment only; the reader is task 4), `jet2/port/tests/bank/pack_sample.py` if it packs through `build_bank.pack`.

**The wanted list.** A text file of lines `want <mask> <hash> <outputs>`: the attribute mask as four hex digits, the source hash as sixteen, the closed word as three (`want 0601 b76ba700eac1443e 605`). Empty lines and lines that start with `#` are skipped. The device appends such lines to its miss file (task 4), so:

- `parse_miss_file(data)` keeps returning the sources and skips `want` lines; a new `parse_wanted(data)` returns the set of `(mask, hash, outputs)` of a file that may hold miss records, want lines, or both. A damaged want line is a `BankError` naming its byte.
- `--wanted <file>` (repeatable) names such files; the want lines of the `--misses` files count as well.

**The build.**

- every pixel entry gets `outputs`: `close_outputs` of what the translation says it reads. Every whole vertex entry and every fallback gets `ALL_OUTPUTS`.
- for each want whose hash and mask are a vertex source of the build and whose word is not `ALL_OUTPUTS`: one more entry, variant `outputs`, named `<hash>-out<word as three hex digits>`, translated with `outputs=<word>`. A want for a source the build does not have is counted and reported in one summary line (`bank: N wanted vertex programs have no source here`), not an error: a list can come from other content. A want whose word is not closed (`close_outputs(word) != word`) is a `BankError`: the device only records closed words.
- output variants are compiled, checked (`check_layout`, `check_attributes`, `check_texcoord_contiguity`, `require_parallel`) and cached like every vertex entry.
- `BANK_VARIANTS['outputs'] = 7`. The bank's key is `(hash, stage, variant, attribute mask, outputs)`, sorted in that order.
- **Bank format 2.** The entry keeps its 32 bytes. Bytes 30-31, the vertex stride in format 1, become the outputs word; the stride is `16 * popcount(mask)` and the reader computes it. Update the format comment at the top of `jet2/port/gxm/bank.h` in this task so the two sides are described in one commit: format 1 and 2 both, what bytes 30-31 are in each, variant 7, the key's fifth part, and the want line.
- the manifest entry records `outputs` (as a number).

- [ ] **Step 1: tests first** (`FakeTools`, as the file's other build tests): the words of a pixel and a vertex entry in the manifest and at bytes 30-31 of the packed entry; a want builds one more entry with the right name, variant and word and its Cg is the translation for that word; a second build compiles nothing again; a want without a source is reported and builds nothing; an unclosed want is refused; want lines and miss records in one file both parse; a damaged want line is refused; two wants with the same word for one source give one entry; the header says format 2; entries are sorted by the five-part key.
- [ ] **Step 2: run, see them fail. Step 3: implement. Step 4: run, see them pass** (the whole of `tools/jet2shaders/tests`).
- [ ] **Step 5: build the real bank.** From `C:\Users\jaylo\jsrf-wt\jet2.out\shaders\hlsl` into `C:\Users\jaylo\jsrf-wt\jet2.out\shaders\bank-m29f` with `--wanted C:\Users\jaylo\jsrf-wt\jet2.out\shaders\keys\wanted.txt` (the main session wrote that file; it holds the title's main pair) and `--perf`. Every pixel program is compiled again (its declaration changed), so allow twenty minutes or more; the command must not run at more than the script's six jobs. Record in the report: the program counts, failures (there must be none that the same build without this plan does not have: compare with `bank-m29b-s4\manifest.json`), how many pixel programs read which word (a table of the ten most common closed words), and the cycles of each output variant against its whole program.
- [ ] **Step 6: commit** `jet2 shaders: the bank holds what each pixel program reads and the vertex programs wanted for it`.

### Task 4: The device reads format 2 and records wants

**Files:** `jet2/port/gxm/bank.{h,cpp}`, `jet2/port/tests/bank/test_bank.cpp`, `bank_image.h`, `pack_sample.py`.

- `ShaderVariant::kOutputs = 7`; `constexpr uint16_t kAllOutputs = 0x07FF`.
- `BankProgram::outputs`. `Bank::open` accepts formats 1 and 2: in format 1 bytes 30-31 are checked as the stride, as today, and every entry's `outputs` is `kAllOutputs`; in format 2 they are the word and `stride` is computed from the mask. An old bank stays loadable so that one eboot can draw with the bank before this plan and the bank after it.
- `int32_t find(uint64_t hash, ShaderStage stage, ShaderVariant variant, uint16_t mask, uint16_t outputs = kAllOutputs) const;` the table is sorted by the five-part key in format 2; in format 1 only `kAllOutputs` can be found.
- `open` refuses a format 2 bank whose entries are not sorted by the five-part key or that holds a key twice, as it does for format 1's four-part key.
- `void LookupLog::want(uint16_t mask, uint64_t hash, uint16_t outputs);` appends `want <mask> <hash> <outputs>\n` in the form of task 3, once a key, under the same limits as `miss` (`kMaximumRecords` keys in all, `maximum_bytes`, nothing after a failed write), and counts in `wants()`. Thread-safe like `miss`.

- [ ] **Step 1: tests first:** a format 2 image (extend `bank_image.h`) gives each entry its word and the computed stride; `find` with a word finds the variant and not the whole program, and without one finds the whole program; a format 1 image opens and every entry reads `kAllOutputs`; an unsorted or doubled five-part key is refused; `want` writes the line once for a key, twice for two keys, and its text is what `build_bank.parse_wanted` reads (the same literal line in both sides' tests); `want` and `miss` share the record limit.
- [ ] **Step 2: run (`jet2/port/tests/bank/run.sh` in WSL), see them fail. Step 3: implement. Step 4: run, see them pass, Vita compile check included.**
- [ ] **Step 5: commit** `jet2 gxm: bank format 2, with the outputs word and the wanted vertex programs`.

### Task 5: The pair takes the variant

**Files:** `jet2/port/gxm/programs.{h,cpp}`, `gxm_sink.cpp`, `draw_census.{h,cpp}`, `gpu_gxm.cpp` (passing the lookup log), tests in `jet2/port/tests/bank/test_programs.cpp` and `jet2/port/tests/sink/`.

- `DrawSetup::whole_vertex` (default false): the draw takes the whole vertex program whatever the pixel program reads.
- `ProgramCache` takes a `LookupLog*` (may be null) at construction.
- in `programs_for`, where a pair is not in the table yet: the fragment entry's `outputs` word is looked up among the vertex shader's variants (`find(vertex.hash, kVertex, kOutputs, vertex.mask, word)`) unless the word is `kAllOutputs`, the vertex shader is a fallback, or `whole_vertex` is set. Found: that entry is patched and drawn, and its `buffer_bytes` is the draw's `vertex_buffer_bytes` (a trimmed program may read fewer uniforms). Not found: the whole program, and `want(...)` on the log.
- `whole_vertex` is part of the pair's key, so the two drawings of a compared frame do not share a pair. Find a free bit; say in the comment which bits the key uses.
- a reference bank's fragment entry (numbered from `bank.size()`) is read through `program_at`, as everything else.
- `DrawPrograms::vertex_trimmed` says the pair draws an output variant. `ProgramStats` gains `trimmed_pairs` and `wanted_pairs` (pairs created, not draws).
- `gxm_sink.cpp`: the frame compare's second drawing (`reference_programs_`) sets `whole_vertex`. The comment there says why: the compare then shows the whole programs against the trimmed ones in one run, with any reference bank, the main bank itself included.
- the census: `CensusDraw` gains `vertex_trimmed`, and the census's first line ends with `; vertex outputs trimmed D draws, V vertices` (after what it prints today; update `test_census.cpp`'s expected lines).

- [ ] **Step 1: tests first** (`test_programs.cpp` has a fake backend and bank images): a pair whose pixel entry has word `0x605` and whose vertex shader has that variant is given the variant's program and its buffer size, and `vertex_trimmed`; without the variant it gets the whole program and one want is logged, once however often the pair is asked for; `whole_vertex` gives the whole program and logs nothing; the same pair asked with and without `whole_vertex` gives two different vertex programs (the key separates them); a fallback vertex shader never takes a variant; a pixel entry with `kAllOutputs` looks nothing up; the last-used and table hits still return what the first call returned. Sink: a compared frame's second drawing asks with `whole_vertex` (the rig's fake cache or backend shows which program was set). Census: the new counts.
- [ ] **Step 2: run (`tests/bank/run.sh`, `tests/sink/run.sh`), see them fail. Step 3: implement. Step 4: run, see them pass, Vita compile and link checks included.**
- [ ] **Step 5: commit** `jet2 gxm: a draw takes the vertex program written for what its pixel program reads`.

### Task 6: Words for the people who build a bank

**Files:** `README.md`, `AGENTS.md`.

- [ ] where the README describes building the shader bank and the miss file: the wanted list (what a want line is, that the device appends them to the miss file, `--wanted`, that a pair without a variant is drawn with the whole program, so a list that lacks pairs costs speed and never a picture), and bank format 2.
- [ ] where AGENTS.md describes the bank and the frame compare: one paragraph with the outputs word's table, the rule that only the builder closes a word, and that the frame compare's second drawing takes whole vertex programs.
- [ ] **commit** `docs: the wanted vertex programs of the shader bank`.

---

## What the main session does afterwards (not the implementer)

1. A whole build with the merged branch, frozen as its own device build.
2. A title run with `bank-m29f`: the miss file's want lines go into `jet2.out\shaders\keys\wanted.txt`; the bank is built again; repeat until a run records none.
3. The frame compare (`JET2_REFERENCE_BANK` set to `bank-m29f` itself, and once to `bank-m29b-s4`) on the shot frames: 0 differing pixels, or the variant that differs is found and the rule fixed.
4. Timing against `bank-m29b-s4` on the same eboot, with Razor CPU and GPU captures.
5. Then, as its own measured step: the fog coordinate on the `FOG` semantic (it compiles in both profiles at the same cost), which frees a pair that reads the fog from writing all four texture coordinates. It changes every program of the bank, so it is kept only if the frame compare is pixel-identical.
