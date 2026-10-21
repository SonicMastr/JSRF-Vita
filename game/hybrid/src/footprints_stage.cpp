#include "footprints_stage.h"

#include <cstddef>
#include <cstring>

#include "footprints.h"
#include "stage/anim_host.h"
#include "stage/ground.h"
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

void probes_updated(const FootprintCall& call, Footprint& out) {
    if (call.ecx == 0) return;
    // One region per probe while they fit, else runs of them cut at the widest gaps (the probes lie in the heap). A list
    // of more than 0x10000 probes overflows the footprint.
    constexpr uint32_t kMaxProbes = 0x10000;
    constexpr uint32_t kFirst = uint32_t(offsetof(stage::GroundProbe, hit));
    constexpr uint32_t kBytes = uint32_t(offsetof(stage::GroundProbe, prev_link)) - kFirst;
    bool truncated = false;
    const auto each = [&](auto visit) {
        uint32_t steps = 0;
        for (xmem::GuestAddr p = xmem::host<stage::GroundWorld>(call.ecx)->first_probe; p != 0;
             p = xmem::host<stage::GroundProbe>(p)->next) {
            if (++steps > kMaxProbes) {
                truncated = true;
                return;
            }
            visit(p + kFirst);
        }
    };
    each_or_clusters(each, kBytes, out);
    if (truncated) out.overflowed = true;
}

void anim_header_reset(const FootprintCall& call, Footprint& out) {
    if (call.ecx == 0) return;
    out.add(xmem::host<stage::AnimHost>(call.ecx)->header, 0x30);
}

void anim_group_filled(const FootprintCall& call, Footprint& out) {
    if (call.ecx == 0) return;
    const stage::AnimHost* host = xmem::host<stage::AnimHost>(call.ecx);
    if (host->groups[1] == 0 || host->header == 0) return;
    out.add(host->groups[1], *xmem::host<uint32_t>(host->header + 0x14) * 0x20);
}

}  // namespace game::footprints
