#pragma once
// Per-thread stand-ins for the Xbox KPCR and KTHREAD that rewritten fs: accesses read (spec §6.2 step 6).
#include <cstdint>
#include <span>
#include <string>
#include <vector>

#include "xbe/xbe.h"

namespace host::runtime {

// Offsets into the fake KPCR (XDK KPCR / NT_TIB layout). On the Xbox, fs: points at the KPCR, so
// original-game "mov eax, fs:[off]" instructions read these fields once rewritten to use our copy.
namespace kpcr_off {
constexpr uint32_t StackBase = 0x04;      // NT_TIB.StackBase: Xbox code indexes TLS pointers below it
constexpr uint32_t StackLimit = 0x08;
constexpr uint32_t Self = 0x18;           // NT_TIB.Self
constexpr uint32_t SelfPcr = 0x1C;
constexpr uint32_t Prcb = 0x20;
constexpr uint32_t Irql = 0x24;           // byte; the CRT at 0x17E3F8 reads it before touching CurrentThread
constexpr uint32_t CurrentThread = 0x28;  // PrcbData.CurrentThread
constexpr uint32_t PrcbData = 0x28;       // the Prcb pointer targets the PrcbData member inside the KPCR
}  // namespace kpcr_off

// Offsets into the fake KTHREAD.
namespace kthread_off {
constexpr uint32_t TlsData = 0x28;
constexpr uint32_t UniqueThread = 0x12C;  // read by XAPI's thread-id helper at 0x147FA7
}  // namespace kthread_off

struct XboxThread {
    // Zero-filled and 0x1000 bytes each, so reads of fields we do not model (for example the Prcb area
    // that the native thread start at 0x147FB4 reads at fs:[0x20]+0x250) see zeros instead of garbage.
    alignas(16) uint8_t kpcr[0x1000] = {};
    alignas(16) uint8_t kthread[0x1000] = {};
    uint32_t slots[64] = {};  // StackBase points one past the end; Xbox reads slots[64 + tls_index]
    std::vector<uint8_t> tls_block;
};

// Fills `t` for the calling Windows thread and installs it as that thread's fake KPCR.
// `tls` may be null (no TLS directory). Fails if the TLS index does not fit the 64-entry slot array.
bool init_xbox_thread(XboxThread& t, const xbe::Tls* tls, std::span<const uint8_t> tls_template, std::string& err);

}  // namespace host::runtime
