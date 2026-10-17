#include "material_record_install.h"
#include "material_record.h"
#include "overrides.h"
#include "typed_game_row.h"
#include "matrix/matrix.h"

namespace native {
namespace {
using game::recomp::Cpu;
using xkrnl::CallConv;

// game/overrides/matrix.inc mappings, qualified with the real helpers by the
// M16 native-hierarchy whole-5C840 oracle. Preserve the M14-D10 call residue.
template<uint32_t Address> struct Helper;
#define MATERIAL_HELPER(address, function, convention) \
    template<> struct Helper<address> { \
        static constexpr auto entry = &function; \
        static constexpr auto callconv = CallConv::convention; \
    };
MATERIAL_HELPER(0x1BA9C0, game::matrix::push, Cdecl)
MATERIAL_HELPER(0x1BAAA0, game::matrix::translate_by, Fastcall)
MATERIAL_HELPER(0x1BAB20, game::matrix::transform_point, Fastcall)
MATERIAL_HELPER(0x1BAA50, game::matrix::pop, Cdecl)
#undef MATERIAL_HELPER

template<uint32_t Address> bool helper_selected() {
    using H = Helper<Address>;
    return game_row_matches(Address, xkrnl::portable_adapter<H::entry, H::callconv>(),
                            xkrnl::portable_call_shape<H::entry, H::callconv>());
}

game::recomp::Function* g_query_slot = nullptr;
struct Calls {
    template<uint32_t Target, uint32_t Return> static void direct(Cpu& c) {
        c.esp -= 4;
        game::recomp::store32(c.esp, Return);
        using H = Helper<Target>;
        run_typed_game_row<H::entry, H::callconv>(c);
    }
    template<uint32_t Target> static void tail(Cpu& c) {
        // 5C979 jumps to pop: it consumes the existing caller return address.
        using H = Helper<Target>;
        run_typed_game_row<H::entry, H::callconv>(c);
    }
    static void indirect_entry(Cpu& c, uint32_t target) {
        // The record routine has already pushed the original CALL's return.
        game::recomp::call_indirect(c, target);
    }
    static void dynamic(Cpu& c, uint32_t target, uint32_t ret) {
        (void)target; // The qualified 5C840 seam calls only 476C0 here.
        c.esp -= 4;
        game::recomp::store32(c.esp, ret);
        // Retain the generated direct-call macro's slot address, then read its
        // current target AFTER pushing the return. Each query may replace it.
        (*g_query_slot)(c);
    }
};

void native_record(Cpu& c) { material_record::draw<Calls>(c); }
}

bool install_material_record(bool& installed, std::string& error) {
    installed = false;
    error.clear();
    if (game::recomp::g_write_hook) return true;
    if (!helper_selected<0x1BA9C0>() || !helper_selected<0x1BAAA0>() ||
        !helper_selected<0x1BAB20>() || !helper_selected<0x1BAA50>()) return true;

    size_t count = 0;
    const auto* entries = game::recomp::dispatch_entries(&count);
    const game::recomp::DispatchEntry* record = nullptr;
    game::recomp::Function* query = nullptr;
    for (size_t i = 0; i < count; ++i) {
        if (entries[i].address == 0x5C840) record = &entries[i];
        if (entries[i].address == 0x476C0) query = entries[i].slot;
    }
    if (!record || !record->slot || !query || !*query || record->ret_bytes != 0) {
        error = "native material record requires the original cdecl entry and dynamic query slot";
        return false;
    }
    if (*record->slot == &native_record) { installed = true; return true; }
    if (*record->slot != record->function) return true;
    g_query_slot = query;
    if (!override_with_function(0x5C840, &native_record)) {
        error = "native material record has no writable translated slot";
        return false;
    }
    installed = true;
    return true;
}
}
