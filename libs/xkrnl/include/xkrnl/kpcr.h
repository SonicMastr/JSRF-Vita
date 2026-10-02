#pragma once
// Field offsets of the per-thread structures Xbox code reads through fs: (spec §6.2 step 6, M2 §4.3). On the
// Xbox, fs: points at the KPCR; the host rewrites every "mov reg, fs:[off]" into a call that reads our copy.
#include <cstdint>

namespace xkrnl {

// The fake KPCR (XDK KPCR, which starts with an NT_TIB).
namespace kpcr_off {
constexpr uint32_t StackBase = 0x04;      // NT_TIB.StackBase: the CRT and XAPI index TLS pointers below it
constexpr uint32_t StackLimit = 0x08;     // NT_TIB.StackLimit (no fs:[0x08] site in symbols/fs_accesses.csv)
constexpr uint32_t Self = 0x18;           // NT_TIB.Self
constexpr uint32_t SelfPcr = 0x1C;        // KPCR.SelfPcr
constexpr uint32_t Prcb = 0x20;           // KPCR.Prcb: points at PrcbData below
constexpr uint32_t Irql = 0x24;           // byte; GetLastError (0x00146401) reads it before touching CurrentThread
constexpr uint32_t PrcbData = 0x28;       // KPCR.PrcbData, whose first field is CurrentThread
constexpr uint32_t CurrentThread = 0x28;  // PrcbData.CurrentThread: the running KTHREAD
}  // namespace kpcr_off

// The thread object body (XDK KTHREAD, followed by the ETHREAD fields XAPI reads).
namespace kthread_off {
// TLS area pointer. Read by XAPI's thread startup at 0x00147ECB (fs:[0x28], then [eax+0x28]) and by the CRT.
constexpr uint32_t TlsData = 0x28;
constexpr uint32_t UniqueThread = 0x12C;  // ETHREAD.UniqueThread, read by XAPI's thread-id helper at 0x00147FA7
}  // namespace kthread_off

// Both are zero-filled at these sizes, so fields we do not model read as 0 instead of garbage. For example the
// main thread's start (0x00147FB9) reads Prcb + 0x250 and skips its debugger TLS fix-up when that is 0.
constexpr uint32_t kKpcrSize = 0x1000;
constexpr uint32_t kKthreadSize = 0x1000;
static_assert(kpcr_off::PrcbData + 0x250 + 4 <= kKpcrSize, "the Prcb read at 0x00147FB9 must stay inside the KPCR");
static_assert(kthread_off::UniqueThread + 4 <= kKthreadSize, "UniqueThread must stay inside the KTHREAD");

}  // namespace xkrnl
