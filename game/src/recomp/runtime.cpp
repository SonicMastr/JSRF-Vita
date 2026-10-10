// The recompiled code's runtime (game/include/game/recomp/runtime.h, spec M13-D7, D8, D11).
#include "game/recomp/runtime.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <mutex>

#include "game/kernel.h"

namespace game::recomp {
namespace {

const Hooks* g_hooks = nullptr;
const DispatchEntry* g_dispatch = nullptr;
size_t g_dispatch_count = 0;
const char* g_xbe_sha1 = "";
uint64_t g_timestamp_reads = 0;
std::mutex g_atomic;

}  // namespace

void stop(uint32_t address, const char* what) {
    char message[256];
    std::snprintf(message, sizeof message, "recompiled code at 0x%08X: %s (spec M13-D12)", unsigned(address), what);
    unreachable(message);
}

void set_hooks(const Hooks* hooks) {
    g_hooks = hooks;
}

void set_dispatch(const DispatchEntry* entries, size_t count, const char* xbe_sha1) {
    g_dispatch = entries;
    g_dispatch_count = count;
    g_xbe_sha1 = xbe_sha1;
}

const DispatchEntry* dispatch_entries(size_t* count) {
    *count = g_dispatch_count;
    return g_dispatch;
}

const char* translation_xbe_sha1() {
    return g_xbe_sha1;
}

namespace {

const DispatchEntry* find_entry(uint32_t address) {
    const DispatchEntry* end = g_dispatch + g_dispatch_count;
    const DispatchEntry* it =
        std::lower_bound(g_dispatch, end, address, [](const DispatchEntry& e, uint32_t a) { return e.address < a; });
    return it != end && it->address == address ? it : nullptr;
}

}  // namespace

Function find_function(uint32_t address) {
    const DispatchEntry* e = find_entry(address);
    if (!e) return nullptr;
    return e->slot ? *e->slot : e->function;
}

bool set_override(uint32_t address, Function override) {
    const DispatchEntry* e = find_entry(address);
    if (!e || !e->slot) return false;
    *e->slot = override ? override : e->function;
    return true;
}

uint32_t original_ret_bytes(uint32_t address) {
    const DispatchEntry* e = find_entry(address);
    return e ? e->ret_bytes : kRetUnknown;
}

void call_guest(Cpu& c, uint32_t target, uint32_t ret) {
    if (!g_hooks || !g_hooks->call_guest) stop(target, "a call to x86 code with no hybrid host");
    g_hooks->call_guest(c, target, ret);
}

void tail_guest(Cpu& c, uint32_t target) {
    if (!g_hooks || !g_hooks->tail_guest) stop(target, "a jump to x86 code with no hybrid host");
    g_hooks->tail_guest(c, target);
}

void call_external(Cpu& c, uint32_t target) {
    if (!g_hooks || !g_hooks->call_external) stop(target, "a call to code that is not translated");
    g_hooks->call_external(c, target);
}

void call_indirect(Cpu& c, uint32_t target) {
    if (const Function f = find_function(target)) {
        f(c);
        return;
    }
    call_external(c, target);
}

uint64_t read_timestamp() {
    if (!g_hooks || !g_hooks->timestamp) stop(0, "RDTSC with no clock");
    ++g_timestamp_reads;
    return g_hooks->timestamp();
}

uint64_t timestamp_reads() {
    return g_timestamp_reads;
}

void atomic_begin() {
    g_atomic.lock();
}

void atomic_end() {
    g_atomic.unlock();
}

// The 80-bit format: a 64-bit significand with an explicit integer bit, a 15-bit exponent biased by 16383, and the
// sign in the top bit of the last two bytes.
double load_f80(uint32_t address) {
    const uint64_t significand = load64(address);
    const uint16_t top = load16(address + 8);
    const int exponent = top & 0x7FFF;
    const double sign = (top & 0x8000) ? -1.0 : 1.0;
    if (exponent == 0 && significand == 0) return sign * 0.0;
    if (exponent == 0x7FFF) {
        return (significand << 1) == 0 ? sign * INFINITY : NAN;
    }
    return sign * std::ldexp(double(significand), exponent - 16383 - 63);
}

void store_f80(uint32_t address, double value) {
    uint64_t significand = 0;
    uint16_t top = std::signbit(value) ? 0x8000 : 0;
    if (std::isnan(value)) {
        significand = 0xC000000000000000ull;
        top |= 0x7FFF;
    } else if (std::isinf(value)) {
        significand = 0x8000000000000000ull;
        top |= 0x7FFF;
    } else if (value != 0.0) {
        int exponent = 0;
        const double fraction = std::frexp(std::fabs(value), &exponent);   // in [0.5, 1)
        significand = uint64_t(std::ldexp(fraction, 64));
        top |= uint16_t(exponent - 1 + 16383);
    }
    store64(address, significand);
    store16(address + 8, top);
}

uint16_t x87_examine(double v) {
    const uint16_t sign = std::signbit(v) ? 0x0200 : 0;
    if (std::isnan(v)) return uint16_t(0x0100 | sign);            // NaN: C0
    if (std::isinf(v)) return uint16_t(0x0500 | sign);            // infinity: C2 C0
    if (v == 0.0) return uint16_t(0x4000 | sign);                 // zero: C3
    if (std::fpclassify(v) == FP_SUBNORMAL) return uint16_t(0x4400 | sign);   // denormal: C3 C2
    return uint16_t(0x0400 | sign);                               // normal: C2
}

}  // namespace game::recomp
