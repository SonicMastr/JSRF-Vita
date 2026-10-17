# Exact small-draw native trial 258

The whole-path investigation identified ten sixteen-vertex draws per frame that repeatedly prove GPU eligibility. Reusing their existing native CPU kernel removes that proof and is substantially cheaper in actual JSRF. This remains a private trial: A9 numerical and rendered-output qualification are incomplete, and the public rendering policy is unchanged.

## Actual controlled runs

Two 150-second devkit runs used one frozen executable, fast-route213, the same warm snapshot, driver, shader policies and CPU scopes. Mode0 retained current255 admission; mode1 selected only the complete137-word G18 program, exact five-attribute declaration, indexed TriangleList shape and ordered192-row constant map. The existing complete CPU lowerer preserved original draw state and indices before returning to VitaGL rendering. No application GXM wrapper was introduced.

SELF SHA256: `c1f9392e008ea042de0e0529d601788a0176e900376bb30ab8c8a32f55bfe0a0`.

ELF SHA256: `cf44acdac646fe33d5888676a92c54ab28eeaba88c6275c898f507605aefe9a1`.

Both run closures, normalized options, mode readbacks, snapshot/SFO/input identities and restored options passed verification. Both PC and PFT captures completed with maximum buffers. Monitor exit-1/software BRKPT is retained honestly: final game logs show run-for elapsed and the application is absent, but a clean game exit code was not observed. The control recovery check found the process already absent; it performed no Resume action.

## Measurements

The later PC windows contain five complete execute scopes each and ten selected draws in each. Independent medians are milliseconds per complete renderer frame; nested rows must not be added.

| Scope | Current255 route | Exact native CPU route |
|---|---:|---:|
| Selected draw bodies, including conversion/upload/submission | 9.915072 | 2.668153 |
| Selected admission | 8.604378 | Bypassed |
| Selected complete CPU lowering | Not selected | 1.607036 |
| Selected buffer upload | 0.053432 | 0.069495 |
| Whole renderer execute | 181.983180 | 176.667577 |
| All admission | 75.724568 | 66.839144 |
| All CPU fallback | 27.797027 | 29.282847 |
| All draw buffer uploads | 21.708036 | 22.778054 |

The selected draw bodies cost about73% less, a7.247ms/frame observed difference. Whole-renderer medians differ by5.316ms, about2.9%. These independent scene populations have580–581 draws per frame and are not paired byte-identical frames. The whole-renderer difference cannot be assigned entirely to the selected route. No production FPS improvement is inferred, and the smaller whole-frame percentage is not a5% veto.

Earlier diagnostic frames1321..1328 independently recorded eighty matches per mode, ten per frame, with zero backward-clock errors or changed source fingerprints. Their selected-body medians were9.3200 versus2.0585ms; complete CPU lowering was1.3365ms. These windows are separate from the later PC captures. Selection and fingerprinting are outside the selected-body clock but included in whole-renderer/process accounting. Fingerprints cover represented vertices, full indices, constants and texture scales; equal32-bit hashes do not prove byte equality or all metadata unchanged.

Producer populations were1453 versus1467 calls over the whole captures. Whole application scheduled residence was2402.004 versus2453.274 core-ms over1121.351 versus1113.654 wall-ms. Inside complete execute clock windows it was2026.092 versus2017.617 core-ms, with different window lengths and work populations. These figures do not establish a reduction in total process CPU consumption. Renderer, producer and process costs remain separate.

## Qualification limits

The existing native kernel matched the interpreter on the retained host fixtures. All5120 host complete-path comparisons matched full MXCSR, x87 control/status and errno; packet omissions required empty indices and identity texture scales. This is not actual-input A9 or GPU equivalence.

On device, all eighty control samples were FPSCR`60000014 -> 60000014`; all eighty CPU-lowering samples were`60000014 -> 80000014`, XOR`e0000000`. Errno stayed zero. Other observed FPSCR bits matched, but incoming sticky bits were already set. These are admission/lowering wrapper boundaries, not whole-draw/caller state or identical-input numerical qualification. The proof-only NZCV exception is **not extended to CPU fallback**. No production state setter, masking, clearing or replay was added. Numerical qualification remains open.

PC captures contain794072/control and811073/native samples, retaining unresolved63389/74619, ambiguous11228/10634 and module-only168822/178314 counts. PFT capture success is not a clean hierarchy qualification; its native warnings/errors remain in the packages. GUI opening/replay and per-draw GPU timing were not verified. A post-capture screenshot attempt failed and supplies no image evidence. No new GPU trace or image-equivalence claim is made.

## Consequence and next work

This establishes a concrete measured opportunity to eliminate repeated admission by choosing existing native work for this exact small-draw group. Before adoption, qualify the actual-input A9 environment and complete rendered path without a new numerical exception. Then investigate other program groups using their own complete conversion/upload costs instead of a blanket vertex threshold.

Ten G18 draw ordinals are consecutive in each retained frame. Batching compatibility is still unproven: the packets omit command/pass boundaries, actual indices and full pixel/render state. Nine fewer submissions per frame is only a conditional ceiling. A compatibility census must identify real uninterrupted runs and exact material/state equality; deriving correctly rebased indices and owning lowered output bytes are separate changes. Removing this group's repeated proof is the larger measured opportunity.

The first ccache-enabled build recorded300 misses and zero new hits; no cache speedup is claimed. Cache hashing and capacity were unchanged. Private sources, tests, frozen binaries and analysis are under `admission-small-native258-v1` in the temporary profiling root. All four captures and matching symbols are in Desktop/jsrf-razor:

- `JSRF-Razor-GLES2-small-control-v258-20261014`
- `JSRF-Razor-GLES2-small-native-v258-20261014`

Each package includes the full actual report, per-frame scopes, raw numerical observations, source/closure identities and checksums. The full investigation remains [admission investigation](2026-10-14-m16-admission-investigation.md).
