#include "game/guest.h"

#include <cstdint>
#include <cstring>

#include "game/kernel.h"

namespace game::guest {

void set_services(const Services* services) {
    detail::g_services = services;
    // What an earlier service resolved means nothing to this one. The entries themselves stay allocated: another
    // thread may still be reading one (they are a few hundred bytes in all, made once per target).
    for (std::atomic<const Resolved*>& bucket : detail::g_resolved) bucket.store(nullptr, std::memory_order_release);
}

const Services* services() {
    return detail::g_services;
}

namespace detail {

Returned call_slow(const Call& c) {
    const Services* s = g_services;
    if (!s || !s->call) game::unreachable("guest call service is not installed (spec M20-D2)");
    if (c.scratch_count == 0) {
        // Ask the service how this shape is made, and keep its answer for the next call (call(), guest.h).
        if (s->resolve && s->generation) {
            Resolved fresh;
            if (s->resolve(c, fresh)) {
                fresh.target = c.target;
                fresh.convention = c.convention;
                fresh.count = c.count;
                fresh.generation = *s->generation;
                const Resolved* published = new Resolved(fresh);
                g_resolved[(c.target >> 4) & (kResolvedBuckets - 1)].store(published, std::memory_order_release);
                return published->run(published->context, c);
            }
        }
        return s->call(c);
    }

    // Out-parameter buffers: reserve each one in guest memory, put the caller's bytes in, point the argument at it,
    // call, and copy the callee's bytes back. Plain locals and no destructors: on the hybrid host a function that
    // holds an object with one registers an exception record at fs:[0], which the game's own code reads (AGENTS
    // "Recompiling game code", "No exception records near guest code").
    if (!s->scratch_reserve || !s->scratch_release)
        game::unreachable("guest call service has no scratch blocks (spec M20-D2)");
    if (c.count > kMaxCallArgs || c.scratch_count > kMaxCallScratch)
        game::unreachable("guest call with too many arguments or scratch buffers (spec M20-D2)");
    uint32_t patched[kMaxCallArgs];
    std::memcpy(patched, c.args, c.count * sizeof(uint32_t));
    xmem::GuestAddr block[kMaxCallScratch];
    uint32_t cookie[kMaxCallScratch];
    for (uint32_t i = 0; i < c.scratch_count; ++i) {
        const Scratch& sc = c.scratch[i];
        if (sc.arg >= c.count) game::unreachable("guest call scratch names an argument it does not have");
        block[i] = s->scratch_reserve(sc.bytes, &cookie[i]);
        std::memcpy(xmem::host<uint8_t>(block[i]), sc.data, sc.bytes);
        patched[sc.arg] = block[i];
    }
    Call inner = c;
    inner.args = patched;
    inner.scratch = nullptr;
    inner.scratch_count = 0;
    const Returned r = s->call(inner);
    for (uint32_t i = c.scratch_count; i-- > 0;) {
        std::memcpy(c.scratch[i].data, xmem::host<uint8_t>(block[i]), c.scratch[i].bytes);
        s->scratch_release(cookie[i]);
    }
    return r;
}

}  // namespace detail
}  // namespace game::guest
