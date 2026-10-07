// The register-keeping entry of a game replacement (spec M12-D13): ECX and EDX come back as the caller left them, and
// EAX too when the row's result is not in it; the stack is cleaned as the row's convention does it; and no host address
// is left on the guest stack, whether the callee returns with its own RET n or as the deterministic guest-entry stub
// does.
#include <doctest/doctest.h>

#include <cstdint>

#include "game/hybrid/replacements.h"
#include "patch/exec_arena.h"
#include "patch/register_keeper.h"

using namespace host::patch;

namespace {

// Targets that clobber ECX and EDX on purpose, as a C++ entry is free to.
int __stdcall stdcall_target(int a, int b) {
    __asm {
        mov ecx, 0xDEAD0001
        mov edx, 0xDEAD0002
    }
    return a * 10 + b;
}
int __cdecl cdecl_target(int a, int b, int c) {
    __asm {
        mov ecx, 0xDEAD0003
        mov edx, 0xDEAD0004
    }
    return a * 100 + b * 10 + c;
}
uint64_t __stdcall wide_target(uint32_t high) {
    return (uint64_t(high) << 32) | 7;   // EDX:EAX
}
void __stdcall void_target(uint32_t) {
    __asm {
        mov eax, 0xDEAD0007
        mov ecx, 0xDEAD0008
        mov edx, 0xDEAD0009
    }
}
// Returns a * 10 + b and pops its two arguments the way xkrnl_guest_entry_common does for a callee that pops them
// (libs/xkrnl/src/x86/stack_switch.cpp): it copies the return address up by the bytes popped and returns from there,
// so the address is left in its first slot and in the second.
__declspec(naked) int moved_return_target() {
    __asm {
        mov eax, [esp + 4]
        imul eax, eax, 10
        add eax, [esp + 8]
        mov ecx, [esp]
        mov [esp + 8], ecx
        add esp, 8
        ret
    }
}
struct ThirtyTwo {
    uint32_t d[32];
};
uint32_t __stdcall many_target(ThirtyTwo t) {   // 32 stack dwords: the disp32 encodings and RET 0x80
    __asm {
        mov ecx, 0xDEAD0005
        mov edx, 0xDEAD0006
    }
    return t.d[0] + t.d[31];
}

// What the caller sees after its call: the registers, how far ESP moved, and the stub's return-address slot.
struct Seen {
    uint32_t eax = 0, ecx = 0, edx = 0;
    int32_t esp_moved = 0;
    uint32_t slot = 0xFFFFFFFF;         // where the callee's RET n leaves the stub's return address
    uint32_t moved_slot = 0xFFFFFFFF;   // where a guest-entry return copies it to
};

const uint8_t* make_stub(ExecArena& arena, const void* target, const KeptCall& call) {
    uint8_t* code = arena.alloc(kRegisterKeepingStubBytes);
    const size_t n = write_register_keeping_stub(code, uintptr_t(target), call);
    CHECK(n <= kRegisterKeepingStubBytes);
    flush_icache(code, n);
    return code;
}

// Pushes b, a (stdcall order), sets EAX, ECX and EDX, calls the stub. The stub's frame lies below the caller's: its
// two saved registers (ECX, EDX: the targets here return in EAX), the two copied arguments, then its own return address
// at caller ESP - 0x20 (before the call); a guest-entry return copies it 8 bytes up, to caller ESP - 0x18.
Seen call_two(const uint8_t* stub, uint32_t a, uint32_t b) {
    Seen s;
    uint32_t eax_, ecx_, edx_, moved, slot, moved_slot;
    __asm {
        mov esi, esp
        push b
        push a
        mov eax, 0x33333333
        mov ecx, 0x11111111
        mov edx, 0x22222222
        call stub
        mov eax_, eax
        mov ecx_, ecx
        mov edx_, edx
        mov eax, esp
        sub eax, esi
        mov moved, eax
        mov eax, [esi - 0x20]
        mov slot, eax
        mov eax, [esi - 0x18]
        mov moved_slot, eax
        mov esp, esi
    }
    s.eax = eax_;
    s.ecx = ecx_;
    s.edx = edx_;
    s.esp_moved = int32_t(moved);
    s.slot = slot;
    s.moved_slot = moved_slot;
    return s;
}

// The same with three cdecl arguments, which the caller pops: the stub's return address is at caller ESP - 0x24.
Seen call_three(const uint8_t* stub, uint32_t a, uint32_t b, uint32_t c) {
    Seen s;
    uint32_t eax_, ecx_, edx_, moved, slot;
    __asm {
        mov esi, esp
        push c
        push b
        push a
        mov ecx, 0x11111111
        mov edx, 0x22222222
        call stub
        mov eax_, eax
        mov ecx_, ecx
        mov edx_, edx
        mov eax, esp
        sub eax, esi
        mov moved, eax
        mov eax, [esi - 0x28]
        mov slot, eax
        mov esp, esi
    }
    s.eax = eax_;
    s.ecx = ecx_;
    s.edx = edx_;
    s.esp_moved = int32_t(moved);
    s.slot = slot;
    return s;
}

// One argument, for the 64-bit result.
Seen call_one(const uint8_t* stub, uint32_t a) {
    Seen s;
    uint32_t eax_, ecx_, edx_, moved;
    __asm {
        mov esi, esp
        push a
        mov eax, 0x33333333
        mov ecx, 0x11111111
        mov edx, 0x22222222
        call stub
        mov eax_, eax
        mov ecx_, ecx
        mov edx_, edx
        mov eax, esp
        sub eax, esi
        mov moved, eax
        mov esp, esi
    }
    s.eax = eax_;
    s.ecx = ecx_;
    s.edx = edx_;
    s.esp_moved = int32_t(moved);
    return s;
}

// 32 dwords d[i] = i + 1 pushed last first, so d[0] is at the lowest address.
Seen call_thirty_two(const uint8_t* stub) {
    Seen s;
    uint32_t eax_, ecx_, edx_, moved, slot;
    __asm {
        mov esi, esp
        mov eax, 32
    push_next:
        push eax
        dec eax
        jnz push_next
        mov ecx, 0x11111111
        mov edx, 0x22222222
        call stub
        mov eax_, eax
        mov ecx_, ecx
        mov edx_, edx
        mov eax, esp
        sub eax, esi
        mov moved, eax
        mov eax, [esi - 0x80 - 0x10 - 0x80]
        mov slot, eax
        mov esp, esi
    }
    s.eax = eax_;
    s.ecx = ecx_;
    s.edx = edx_;
    s.esp_moved = int32_t(moved);
    s.slot = slot;
    return s;
}

}  // namespace

TEST_CASE("a register-keeping stub gives the caller back its ECX and EDX (spec M12-D13)") {
    ExecArena arena;
    SUBCASE("a callee that pops its arguments") {
        const Seen s = call_two(make_stub(arena, &stdcall_target, {2, true, true, false}), 4, 2);
        CHECK(s.eax == 42u);
        CHECK(s.ecx == 0x11111111u);
        CHECK(s.edx == 0x22222222u);
        CHECK(s.esp_moved == 0);   // RET 8, as the original's
        CHECK(s.slot == 0u);       // the return address into the stub is not left behind
    }
    SUBCASE("a callee that returns as the guest-entry stub does: both copies of the return address are zeroed") {
        const Seen s = call_two(make_stub(arena, reinterpret_cast<const void*>(&moved_return_target),
                                          {2, true, true, false}),
                                4, 2);
        CHECK(s.eax == 42u);
        CHECK(s.ecx == 0x11111111u);
        CHECK(s.edx == 0x22222222u);
        CHECK(s.esp_moved == 0);
        CHECK(s.slot == 0u);
        CHECK(s.moved_slot == 0u);
    }
    SUBCASE("a row with no result in EAX gives EAX back too") {
        const Seen s = call_one(make_stub(arena, &void_target, {1, true, true, true}), 5);
        CHECK(s.eax == 0x33333333u);
        CHECK(s.ecx == 0x11111111u);
        CHECK(s.edx == 0x22222222u);
        CHECK(s.esp_moved == 0);
    }
    SUBCASE("a cdecl callee: the caller pops") {
        const Seen s = call_three(make_stub(arena, &cdecl_target, {3, false, true, false}), 1, 2, 3);
        CHECK(s.eax == 123u);
        CHECK(s.ecx == 0x11111111u);
        CHECK(s.edx == 0x22222222u);
        CHECK(s.esp_moved == -12);   // the three arguments are still there for the caller
        CHECK(s.slot == 0u);
    }
    SUBCASE("a 64-bit result keeps the callee's EDX") {
        const Seen s = call_one(make_stub(arena, &wide_target, {1, true, false, false}), 9);
        CHECK(s.eax == 7u);
        CHECK(s.edx == 9u);
        CHECK(s.ecx == 0x11111111u);
        CHECK(s.esp_moved == 0);
    }
    SUBCASE("32 stack dwords, past every 8-bit displacement") {
        const Seen s = call_thirty_two(make_stub(arena, &many_target, {32, true, true, false}));
        CHECK(s.eax == 1u + 32u);
        CHECK(s.ecx == 0x11111111u);
        CHECK(s.edx == 0x22222222u);
        CHECK(s.esp_moved == 0);
        CHECK(s.slot == 0u);
    }
}

TEST_CASE("a row's kept call follows its convention and result (spec M12-D13)") {
    const game::Replacement two = JSRF_REPLACE(0x1000, stdcall_target, "558BEC83EC");
    CHECK(kept_call_of(two).stack_dwords == 2);
    CHECK(kept_call_of(two).callee_pops);
    CHECK(kept_call_of(two).keep_edx);
    const game::Replacement three = JSRF_REPLACE(0x1000, cdecl_target, "558BEC83EC");
    CHECK(kept_call_of(three).stack_dwords == 3);
    CHECK_FALSE(kept_call_of(three).callee_pops);
    CHECK_FALSE(kept_call_of(JSRF_REPLACE(0x1000, wide_target, "558BEC83EC")).keep_edx);
    // EAX is kept when the result is elsewhere or there is none.
    CHECK_FALSE(kept_call_of(two).keep_eax);
    CHECK(kept_call_of(JSRF_REPLACE(0x1000, void_target, "558BEC83EC")).keep_eax);
    CHECK_FALSE(kept_call_of(JSRF_REPLACE(0x1000, wide_target, "558BEC83EC")).keep_eax);
}
