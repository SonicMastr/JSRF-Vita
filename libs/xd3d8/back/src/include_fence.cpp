// The include fence of xd3d8_back (spec M18-D4.1): the Direct3D recorder's back reads only its packets, the immutable
// host objects they name and its own state. It never reads guest memory or the D3D shadow globals and never calls the
// kernel, and this translation unit makes the build enforce that: it is compiled with exactly the back's include path,
// and it stops the build when any header that would give the back guest memory, the kernel or the front's state is
// reachable from it. The ctest xd3d8_back_fence (tests/cmake/xd3d8_back_fence) plants each of them on the path and checks
// that the build fails here, with this message.
#if __has_include(<xmem/guest.h>) || __has_include(<xkrnl/log.h>) || __has_include(<xkrnl/kernel.h>) || \
    __has_include(<xd3d8/xd3d8.h>) || __has_include("shadows.h") || __has_include("device.h")
#error "xd3d8_back must not see guest memory, the kernel or the shadows (spec M18-D4.1)"
#endif

namespace xd3d8::detail {
// Something to compile, so the unit is not empty.
extern const char kBackIncludeFence[] = "xd3d8_back: no guest memory, no kernel, no shadows";
}  // namespace xd3d8::detail
