#include <xplat/xplat.h>
#include <cstdint>
#include <vector>

namespace {
uint64_t now = 0;
uint64_t oversleep = 0;
std::vector<uint32_t> calls;
void reset(uint64_t start = 0) { now = start; oversleep = 0; calls.clear(); }
}
extern "C" uint64_t xplat_monotonic_ns() { return now; }
int sceKernelDelayThreadCB(uint32_t usec) {
    calls.push_back(usec);
    now += uint64_t(usec) * 1000 + oversleep;
    return usec ? 0 : -1; // Device rejects zero, including sub-microsecond SDL truncation.
}
int main() {
    for (const uint64_t ns : {1ull, 999ull, 1000ull, 1001ull}) {
        reset();
        xplat_sleep_ns(ns);
        if (calls.size() != 1 || calls[0] == 0 || now < ns || now - ns >= 1000) return 1;
    }
    reset();
    xplat_sleep_ns(0);
    if (calls != std::vector<uint32_t>{1}) return 2;
    reset();
    oversleep = 7000;
    xplat_sleep_ns(1'000'010'000);
    if (calls != std::vector<uint32_t>{1'000'000, 3}) return 3;
    reset(UINT64_MAX - 2000);
    xplat_sleep_ns(UINT64_MAX);
    if (calls != std::vector<uint32_t>{2} || now != UINT64_MAX) return 4;
    return 0;
}
