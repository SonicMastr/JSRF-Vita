#include "model_walker_install.h"
#include "model_walker.h"
#include "overrides.h"
#include "typed_game_row.h"
#include "math/math.h"
#include "matrix/matrix.h"

namespace native {
namespace {
using game::recomp::Cpu;
using xkrnl::CallConv;

// Verified game/overrides/{matrix,math}.inc mappings, qualified by private run 301's
// real-helper oracle. No arithmetic, guest residue or callback floor changes.
template<uint32_t Address> struct Helper;
#define MODEL_HELPER(address, function, convention) \
    template<> struct Helper<address> { \
        static constexpr auto entry = &function; \
        static constexpr auto callconv = CallConv::convention; \
    };
MODEL_HELPER(0x1BA9C0, game::matrix::push, Cdecl)
MODEL_HELPER(0x1BAAA0, game::matrix::translate_by, Fastcall)
MODEL_HELPER(0x14C8B0, game::math::lerp, Fastcall)
MODEL_HELPER(0x1BAC50, game::matrix::rotate_xyz, Fastcall)
MODEL_HELPER(0x1BB270, game::matrix::scale_by, Fastcall)
MODEL_HELPER(0x1BAAE0, game::matrix::translate_back_by, Fastcall)
MODEL_HELPER(0x1BA950, game::matrix::store, Fastcall)
MODEL_HELPER(0x1BAA50, game::matrix::pop, Cdecl)
#undef MODEL_HELPER

template<uint32_t Address> bool helper_selected() {
    using H = Helper<Address>;
    return game_row_matches(Address, xkrnl::portable_adapter<H::entry, H::callconv>(),
                            xkrnl::portable_call_shape<H::entry, H::callconv>());
}

game::recomp::Function* g_angle_slot = nullptr;
struct Calls {
    template<uint32_t Target, uint32_t Return> static void direct(Cpu& c) {
        c.esp -= 4;
        game::recomp::store32(c.esp, Return);
        if constexpr (Target == 0x5D3B0) {
            // Cache the slot's address once, but load its current function on
            // each call, just like the generated native direct-call macro.
            (*g_angle_slot)(c);
        } else {
            using H = Helper<Target>;
            run_typed_game_row<H::entry, H::callconv>(c);
        }
    }
    static void indirect_entry(Cpu& c, uint32_t target) { game::recomp::call_indirect(c, target); }
    static void recurse(Cpu& c, uint32_t ret, game::recomp::Function walker) {
        c.esp -= 4;
        game::recomp::store32(c.esp, ret);
        walker(c);
    }
};

void native_walker(Cpu& c) { model_walker::walk<Calls>(c); }
}

bool install_model_walker(bool& installed, std::string& error) {
    installed = false;
    error.clear();
    if (game::recomp::g_write_hook) return true;
    if (!helper_selected<0x1BA9C0>() || !helper_selected<0x1BAAA0>() ||
        !helper_selected<0x14C8B0>() || !helper_selected<0x1BAC50>() ||
        !helper_selected<0x1BB270>() || !helper_selected<0x1BAAE0>() ||
        !helper_selected<0x1BA950>() || !helper_selected<0x1BAA50>()) return true;

    size_t count = 0;
    const auto* entries = game::recomp::dispatch_entries(&count);
    const game::recomp::DispatchEntry* walker = nullptr;
    game::recomp::Function* angle = nullptr;
    for (size_t i = 0; i < count; ++i) {
        if (entries[i].address == 0x5E9B0) walker = &entries[i];
        if (entries[i].address == 0x5D3B0) angle = entries[i].slot;
    }
    if (!walker || !walker->slot || !angle || !*angle || walker->ret_bytes != 0) {
        error = "native model walker requires the original cdecl entry and dynamic angle slot";
        return false;
    }
    if (*walker->slot == &native_walker) { installed = true; return true; }
    if (*walker->slot != walker->function) return true;
    g_angle_slot = angle;
    if (!override_with_function(0x5E9B0, &native_walker)) {
        error = "native model walker has no writable translated slot";
        return false;
    }
    installed = true;
    return true;
}
}
