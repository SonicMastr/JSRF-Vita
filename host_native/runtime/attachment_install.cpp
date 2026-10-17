#include "attachment_install.h"

#include "attachment_simulation.h"
#include "overrides.h"
#include "typed_game_row.h"

#include <game/recomp/runtime.h>

#include "math/math.h"
#include "matrix/matrix.h"
#include "rng.h"

#include <cstddef>
#include <cstring>

namespace native {
namespace {
using game::recomp::Cpu;
using xkrnl::CallConv;

constexpr uint32_t kAttachment = 0x00015520;

// The nineteen functions the body calls, with the portable function and convention of each one's row in
// game/overrides/{math,matrix,rng}.inc. The body calls each through its typed bridge, so a helper whose selected row
// is anything else (a different function or shape, a plain adapter, another owner) keeps the whole translation.
template <uint32_t Address>
struct Helper;
#define ATTACHMENT_HELPER(address, function, convention)            \
    template <>                                                     \
    struct Helper<address> {                                        \
        static constexpr auto entry = &function;                    \
        static constexpr auto callconv = CallConv::convention;      \
    };
ATTACHMENT_HELPER(0x14C2D0, game::rng_next_unit, Cdecl)
ATTACHMENT_HELPER(0x14C300, game::math::add, Fastcall)
ATTACHMENT_HELPER(0x14C410, game::math::normalize, Fastcall)
ATTACHMENT_HELPER(0x14C460, game::math::normalize_and_length, Fastcall)
ATTACHMENT_HELPER(0x14C4C0, game::math::subtract, Fastcall)
ATTACHMENT_HELPER(0x14C530, game::math::distance, Fastcall)
ATTACHMENT_HELPER(0x14C5C0, game::math::normalize_to, Fastcall)
ATTACHMENT_HELPER(0x14C620, game::math::sin_of, Fastcall)
ATTACHMENT_HELPER(0x14C690, game::math::round_float, Cdecl)
ATTACHMENT_HELPER(0x14C6B0, game::math::length, Fastcall)
ATTACHMENT_HELPER(0x14C730, game::math::add_scaled_in_place, Fastcall)
ATTACHMENT_HELPER(0x1BA950, game::matrix::store, Fastcall)
ATTACHMENT_HELPER(0x1BA9C0, game::matrix::push, Cdecl)
ATTACHMENT_HELPER(0x1BAA00, game::matrix::push_identity, Cdecl)
ATTACHMENT_HELPER(0x1BAA50, game::matrix::pop, Cdecl)
ATTACHMENT_HELPER(0x1BAAA0, game::matrix::translate_by, Fastcall)
ATTACHMENT_HELPER(0x1BAB20, game::matrix::transform_point, Fastcall)
ATTACHMENT_HELPER(0x1BAC00, game::matrix::transform_vector, Fastcall)
ATTACHMENT_HELPER(0x1BAC70, game::matrix::rotate_axis, Fastcall)
#undef ATTACHMENT_HELPER

template <uint32_t Address>
bool helper_selected() {
    using H = Helper<Address>;
    return game_row_matches(Address, xkrnl::portable_adapter<H::entry, H::callconv>(),
                            xkrnl::portable_call_shape<H::entry, H::callconv>());
}

template <uint32_t... Address>
bool all_selected() {
    return (helper_selected<Address>() && ...);
}

struct Calls {
    // The original's CALL: push its return address, then the helper's typed bridge, which leaves the guest stack and
    // registers as the hybrid host's register-keeping entry does (spec M14-D10).
    template <uint32_t Target, uint32_t Return>
    static void direct(Cpu& c) {
        attachment::detail::push(c, Return);
        using H = Helper<Target>;
        run_unobserved_typed_game_row<H::entry, H::callconv>(c);
    }
};

void native_attachment(Cpu& c) { attachment::run<Calls>(c); }
}  // namespace

bool install_attachment(bool& installed, std::string& error) {
    installed = false;
    error.clear();
    if (game::recomp::g_write_hook) return true;
    if (!all_selected<0x14C2D0, 0x14C300, 0x14C410, 0x14C460, 0x14C4C0, 0x14C530, 0x14C5C0, 0x14C620, 0x14C690,
                      0x14C6B0, 0x14C730, 0x1BA950, 0x1BA9C0, 0x1BAA00, 0x1BAA50, 0x1BAAA0, 0x1BAB20, 0x1BAC00,
                      0x1BAC70>())
        return true;

    size_t count = 0;
    const game::recomp::DispatchEntry* entries = game::recomp::dispatch_entries(&count);
    const game::recomp::DispatchEntry* attachment = nullptr;
    for (size_t i = 0; i < count; ++i) {
        if (entries[i].address == kAttachment) {
            attachment = &entries[i];
            break;
        }
    }
    // 0x00015B9A is a bare RET: the body pops only the return address.
    if (!attachment || !attachment->function || !attachment->slot || !*attachment->slot ||
        attachment->ret_bytes != 0) {
        error = "native attachment 0x00015520 requires the original entry, a non-null slot and RET 0";
        return false;
    }
    if (*attachment->slot == &native_attachment) {
        installed = true;
        return true;
    }
    if (*attachment->slot != attachment->function) return true;   // another override owns it
    if (!override_with_function(kAttachment, &native_attachment)) {
        error = "native attachment 0x00015520 has no writable translated slot";
        return false;
    }
    installed = true;
    return true;
}
}  // namespace native
