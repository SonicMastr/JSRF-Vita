#include "footprints_stage.h"

#include <cstddef>
#include <cstring>

#include "footprints.h"
#include "stage/stage.h"

namespace game::footprints {

void pending_sorted(const FootprintCall& call, Footprint& out) {
    if (call.ecx == 0) return;
    constexpr uint32_t kFirst = uint32_t(offsetof(stage::StageDraw, pending_first));
    constexpr uint32_t kEnd = uint32_t(offsetof(stage::StageDraw, bucket_last_link) + sizeof(stage::StageDraw::bucket_last_link));
    out.add(call.ecx + kFirst, kEnd - kFirst);
    // Every other dword the pass writes is a node's `next`: each node's own (cleared), and the ones the bucket and
    // list last links name, which are nodes' too. A list longer than kMaxNodes (or one that loops, which the original
    // survives by clearing each link as it goes) overflows the footprint, which stops an A/B run.
    constexpr uint32_t kMaxNodes = 0x10000;
    constexpr uint32_t kNext = uint32_t(offsetof(stage::PendingNode, next));
    const xmem::GuestAddr first = xmem::host<stage::StageDraw>(call.ecx)->pending_first;
    bool truncated = false;
    const auto each = [&](auto visit) {
        uint32_t steps = 0;
        for (xmem::GuestAddr n = first; n != 0;) {
            if (++steps > kMaxNodes) {
                truncated = true;
                return;
            }
            visit(n + kNext);
            std::memcpy(&n, xmem::host<uint8_t>(n + kNext), 4);   // a node may be at any address
        }
    };
    each_or_clusters(each, 4, out);
    if (truncated) out.overflowed = true;
}

}  // namespace game::footprints
