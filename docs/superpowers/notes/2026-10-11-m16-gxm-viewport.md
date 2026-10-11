# GXM viewport transforms and surface clipping

The private native game run reaches the later title segment, then the diagnostic
backend rejects a draw because its viewport exceeds the current attachment.
That restriction confuses the viewport transform with the color surface's
storage bounds. The installed SDK `gxm/context.h` declarations for
`sceGxmSetViewport` and `sceGxmBeginScene`, and the Graphics Internals guide's
viewport/region-clipping section, distinguish these: viewport coordinates
define an affine transform; scene region clipping and the color surface limit
the resulting stores.

Target admission now preserves the draw's transform within the existing finite,
positive, 4096-coordinate envelope. Native vertex payload target dimensions
must still match their pass. A larger inherited viewport is accepted; it is
never resized to the attachment. Negative/nonfinite dimensions and transforms
outside the existing envelope remain rejected.

The unit regression first fails for 18x13 and inherited 640x480 viewports on a
17x13 target, then passes with the corrected admission. Windows x86/x64 GXM
checks each pass 56 cases / 5,008 assertions; Linux GCC/Clang targeted checks
each pass 78 cases / 5,359 assertions.

Two added device frames draw red/blue halves through a 34x26 viewport into a
17x13 target, then sample that target on the back buffer. Only the red half
survives clipping. A second frame offsets the transform by (2,1), retaining
the expected black border. Resizing the viewport would incorrectly expose
blue pixels, so the checks distinguish transform preservation from fitting
geometry to the target. Target passes retain zero incremental CPU image
traffic.

Normal and Razor full device suites pass 1,590 frames / 1,658 scenes per geometry
pool, including 46 target frames. Texture counters remain 6,412 uploaded bytes,
11,040 initialized bytes, six copy-on-write images and 848 preserved mip bytes.
Both complete suites drain resources and restore their original memory totals.
Normal and Razor native probes also retain 145 ordinary parity cases and 24
point cases per pool at max 0/255, including shared fixed/native cache pressure
and recovery. SDK and targeted host builds remain warning-free. Matching
executables, banks, source overlays and logs are frozen privately outside the
repository in `gxm-viewport-qualified-inputs-v1`.

The private native game run with corrected admission subsequently reaches guest
frame 2,251, with 30,458 fixed GPU vertex draws and 11,828 programmable GPU
vertex draws. It also records 8,312 numeric CPU fallbacks; no bank misses or
program-budget rejections occur. These counters establish execution, not pixel
or performance parity. An additional private late eight-MiB allocation probe
fails before images or Razor captures are taken. The startup eight-MiB probe
passes; because M15's initial reserve includes future thread stacks, later
capacity requires measured accounting rather than a second full startup
reservation. Actual runtime memory qualification remains open. The public
startup requirement is unchanged.
