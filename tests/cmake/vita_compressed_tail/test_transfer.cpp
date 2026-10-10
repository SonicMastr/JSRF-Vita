// Exercise the real SDK wrapper: ordering, failure preservation and guarded
// delegation. No driver or game bytes are involved.
#include <psp2/gxm.h>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <vector>

namespace {
void require(bool value) { if (!value) std::abort(); }
std::vector<int> events;
int finish_result = 0, delegated = 0;
std::array<uint8_t, 32> source{}, destination{};
struct Transfer {
    uint32_t width = 0, height = 0, key = 0, mask = 0;
    SceGxmTransferColorKeyMode mode = SCE_GXM_TRANSFER_COLORKEY_NONE;
    SceGxmTransferFormat from_format = SCE_GXM_TRANSFER_FORMAT_RAW64, to_format = from_format;
    SceGxmTransferType from_type = SCE_GXM_TRANSFER_LINEAR, to_type = SCE_GXM_TRANSFER_SWIZZLED;
    const void* from = source.data() + 1;
    void* to = destination.data() + 1;
    uint32_t from_x = 0, from_y = 0, to_x = 0, to_y = 0;
    int32_t from_stride = 2, to_stride = 2;
    SceGxmSyncObject* sync = nullptr;
    uint32_t flags = 0;
    const SceGxmNotification* notification = nullptr;
    int run() const {
        return __wrap_sceGxmTransferCopy(width, height, key, mask, mode, from_format, from_type,
            from, from_x, from_y, from_stride, to_format, to_type, to, to_x, to_y, to_stride,
            sync, flags, notification);
    }
};
Transfer expected;
}

void glFinish() { events.push_back(1); }
int sceGxmTransferFinish() {
    require(events == std::vector<int>{1});
    for (uint8_t byte : destination) require(byte == 0xA5);
    events.push_back(2);
    return finish_result;
}
extern "C" int __real_sceGxmTransferCopy(uint32_t w, uint32_t h, uint32_t key, uint32_t mask,
    SceGxmTransferColorKeyMode mode, SceGxmTransferFormat ff, SceGxmTransferType ft,
    const void* from, uint32_t fx, uint32_t fy, int32_t fs, SceGxmTransferFormat tf, SceGxmTransferType tt,
    void* to, uint32_t tx, uint32_t ty, int32_t ts, SceGxmSyncObject* sync, uint32_t flags,
    const SceGxmNotification* notification) {
    require(w == expected.width && h == expected.height && key == expected.key && mask == expected.mask &&
        mode == expected.mode && ff == expected.from_format && ft == expected.from_type && from == expected.from &&
        fx == expected.from_x && fy == expected.from_y && fs == expected.from_stride &&
        tf == expected.to_format && tt == expected.to_type && to == expected.to &&
        tx == expected.to_x && ty == expected.to_y && ts == expected.to_stride &&
        sync == expected.sync && flags == expected.flags && notification == expected.notification);
    ++delegated;
    return -123;
}

int main() {
    for (size_t i = 0; i < source.size(); ++i) source[i] = uint8_t(i);
    destination.fill(0xA5);
    require(Transfer{}.run() == 0);
    require(events == std::vector<int>({1, 2}) && delegated == 0);
    for (size_t i = 1; i <= 8; ++i) require(destination[i] == source[i]);
    require(destination[0] == 0xA5 && destination[9] == 0xA5);
    events.clear(); destination.fill(0xA5); finish_result = -456;
    require(Transfer{}.run() == -456);
    require(events == std::vector<int>({1, 2}) && delegated == 0);
    for (uint8_t byte : destination) require(byte == 0xA5);
    finish_result = 0;

    // Every guard declines independently, with all arguments preserved.
    for (int guard = 0; guard < 20; ++guard) {
        Transfer t;
        switch (guard) {
            case 0: t.width = t.height = 1; break;
            case 1: t.height = 1025; break;
            case 2: t.from_format = static_cast<SceGxmTransferFormat>(0); break;
            case 3: t.to_format = SCE_GXM_TRANSFER_FORMAT_RAW128; break;
            case 4: t.from_type = SCE_GXM_TRANSFER_SWIZZLED; break;
            case 5: t.to_type = SCE_GXM_TRANSFER_LINEAR; break;
            case 6: t.from = nullptr; break;
            case 7: t.to = nullptr; break;
            case 8: t.from_x = 1; break;
            case 9: t.from_y = 1; break;
            case 10: t.to_x = 1; break;
            case 11: t.to_y = 1; break;
            case 12: t.from_stride = -1; break;
            case 13: t.to_stride = -1; break;
            case 14: t.key = 1; break;
            case 15: t.mask = 1; break;
            case 16: t.sync = reinterpret_cast<SceGxmSyncObject*>(&t); break;
            case 17: t.flags = 1; break;
            case 18: t.notification = reinterpret_cast<const SceGxmNotification*>(&t); break;
            case 19: t.mode = static_cast<SceGxmTransferColorKeyMode>(1); break;
        }
        events.clear(); destination.fill(0xA5); expected = t;
        require(t.run() == -123);
        require(events.empty() && delegated == guard + 1);
        for (uint8_t byte : destination) require(byte == 0xA5);
    }
    std::puts("compressed tail wrapper: guarded delegation and GPU ordering passed");
}
