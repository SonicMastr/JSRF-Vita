# Exact constant-query experiment261

The within-proof opportunity is 671,888 of 1,514,832 lane unions (44.36%), not
the earlier 55.60% figure that also includes reuse between separate proofs.
An eight-entry exact-query cache retains the ordered raw union only within one
proof. Singleton reads, original arithmetic, reasons and fallback remain.

The private integration changes one guarded renderer-helper callsite. Original
public xshader admission and shader-construction callers remain unchanged.
Independent frozen-ELF inspection confirms both call paths. Constants are
already owned, finite normal/signed-zero singleton ranges at this renderer
boundary; arbitrary public-helper endpoint domains are not newly authorized.

Host tests pass 324,904 comparisons with zero verdict/reason/raw-union/source/
MXCSR/x87/errno differences across the represented 16 host state seeds. These
include 125,632 complete retained-wrapper comparisons and 3,050 distinct captured
proof inputs. Cortex-A9 static stack reports are 1,576 bytes for the candidate
proof versus 1,152 for original, plus a 32-byte dispatcher; stack caps are
unchanged. No candidate or dispatcher FPSCR writes appear in disassembly.

Actual JSRF qualification is **incomplete** at this checkpoint. The first
90-second run ends at frame1288 before qualification begins. The 180-second
retry captures 2,675 complete proof records over frames1321–1327 and 85,600
comparisons. Every represented outgoing FPSCR bit, errno, verdict and reason
matches, with all32 expected rounding/FZ/DN/sticky seed words independently
checked. Frame1328 and the terminal fixture END/I/O/restoration summary are
absent. Neither run completes the planned qualification gate.

The retry raw SHA256 is
`82e877c31406ffc2cc7ca0518e6d72584e427b0033fc738e176b08163ccefb0b`.
Its 25,568,740-byte file and matching SELF/ELF are under Desktop/jsrf-razor's
`JSRF-Razor-GLES2-query-qualification-retry-v261-20261014` package.

Performance modes0/1 are separate process launches of the same frozen image;
they perform no fixture seeding or recording. Actual trace results and final
adoption decision follow below when both runs are closed. No stable60, image
equivalence or production adoption is established at this checkpoint.

SELF SHA256:
`d3c03ea68a098735fc70305ee58fc03c7e88b8cd11f25e0426e740480daf4407`.
ELF SHA256:
`da517d01fa6c39ada7a6d587c21c1a7c28f16bffc48b445cdd5154d00e903d0b`.

## Completed actual261 evidence

The subsequent240-second run of the identical frozen image finishes all eight
frames1321–1328:3,056 actual proof inputs and97,792 paired original/candidate
comparisons across32 seeds. All represented outgoing FPSCR bits, including NZCV,
errno, verdict and first reason match. Independent seed-schedule and normal/
signed-zero constant-domain checks pass. Matching END reports failures=0/io=0;
owner restoration checks pass. Raw SHA256 is
`27083adb381e428320e4266fb9cb88a15ccb1047036855f710a1ad0231d5bc13`,
29,218,528 bytes. Earlier incomplete attempts stay explicitly incomplete.

Five complete PC execute windows per performance mode have243 admissions,
224 native lookups and19 fallbacks each. Admission recorded scheduled overlap
averages76.854 to74.414ms/frame (2.440ms,3.175% lower). Wall means77.638 to76.438ms
retain every sample, including the candidate84.569ms outlier with74.466ms
scheduled overlap. Renderer scheduled means183.858 to180.749ms and wall means
189.188 to182.897ms; independent windows and variation elsewhere prevent
crediting that entire renderer change to the cache. Nested scopes are not added.
Scheduled overlap is recorded scheduler evidence, not exclusive instruction cost.

The two frame1329 BMP files are byte-identical,921,654 bytes, SHA256
`4454005e1a5d52c316c68655e7671e886db0babc836802c0c36eba504e6d1bcc`.
Visual inspection shows the city/title menu. This is one-frame image evidence.
Both performance modes retain max-buffer PC/PFT captures and matching symbols.
PFT callgraph fragments/overflow warnings limit function timing; no GUI replay
or new GPU timing is claimed. The stable60 objective remains unmet.

All three final runs finish run-for, leave the application absent and restore
options, HUD and mode bytes. Performance monitor exits-1 are independently
recovered from run-for/application evidence; numeric monitor exits0. Guest
exit codes remain unobserved. Four original public source hashes remain
unchanged. This is a qualified private candidate pending public integration,
not a production adoption. No5% veto rejects its smaller CPU saving.

Artifacts: Desktop/jsrf-razor/JSRF-Razor-GLES2-query-control-v261-20261014,
query-candidate-v261 and query-qualification-complete-v261 packages. Their
README files link traces, matching ELF, source, host/device comparisons and
limits. The public helper and shader-construction path were not replaced.
