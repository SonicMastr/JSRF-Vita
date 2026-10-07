// Convention bindings (spec M9-D3): a portable function, which has no convention keyword, stands in for a __fastcall
// or __stdcall original through an entry with that convention; the row takes the entry's convention and the portable
// function's name.
#include <doctest/doctest.h>

#include <cstdint>
#include <string>
#include <type_traits>

#include "game/hybrid/replacements.h"

namespace {

// Portable functions: plain C++, as the core writes them.
int add_into(int* out, int a, int b) {
    *out = a + b;
    return a + b + 1;
}
float halve(float x) {
    return x * 0.5f;
}
void store_byte(uint8_t* out, uint8_t value) {
    *out = value;
}

// A method as the core writes it (spec M12-D4): the object first, as a plain parameter.
struct Counter {
    int total;
};
int add_twice(Counter* self, int a, int b) {
    self->total += a + b;
    return self->total * 2;
}

// Calls `function` the way the game calls a __thiscall method: `self` in ECX, the arguments pushed right to left, a
// junk value left in EDX, and the callee popping its arguments. `balanced` says whether ESP came back where it was.
int call_as_thiscall(const void* function, Counter* self, int a, int b, bool* balanced) {
    int result = 0;
    uint32_t esp_before = 0, esp_after = 0;
    __asm {
        mov esp_before, esp
        push b
        push a
        mov ecx, self
        mov edx, 0xDEADBEEF
        call function
        mov result, eax
        mov esp_after, esp
    }
    *balanced = esp_before == esp_after;
    return result;
}

}  // namespace

TEST_CASE("bindings: a portable function bound as fastcall takes ECX and EDX, and keeps its name") {
    using Entry = decltype(&game::detail::Fastcall<&add_into>::entry);
    static_assert(std::is_same_v<Entry, int(__fastcall*)(int*, int, int)>);
    const game::Replacement r = JSRF_REPLACE_FASTCALL(0x00012340, add_into, "8B442404C3");
    CHECK(std::string(r.name) == "add_into");
    CHECK(r.convention == game::Convention::Fastcall);
    CHECK(r.returns == game::Returns::Eax);
    CHECK(r.arg_dwords == 3);   // ECX, EDX and one stack dword
    CHECK(r.takes_pointers);
    CHECK(r.function == reinterpret_cast<const void*>(&game::detail::Fastcall<&add_into>::entry));
    CHECK(r.ab_entry ==
          reinterpret_cast<const void*>(&game::detail::Ab<&game::detail::Fastcall<&add_into>::entry>::entry));
    // Called the way the game calls the original: through a __fastcall pointer.
    int out = 0;
    CHECK(reinterpret_cast<Entry>(const_cast<void*>(r.function))(&out, 2, 3) == 6);
    CHECK(out == 5);

    const game::Replacement v = JSRF_REPLACE_FASTCALL(0x00012380, store_byte, "8A54240488");
    CHECK(v.returns == game::Returns::Nothing);
    uint8_t byte = 0;
    reinterpret_cast<void(__fastcall*)(uint8_t*, uint8_t)>(const_cast<void*>(v.function))(&byte, 0x5A);
    CHECK(byte == 0x5A);
}

TEST_CASE("bindings: a portable function bound as stdcall, with a float result in ST0") {
    using Entry = decltype(&game::detail::Stdcall<&halve>::entry);
    static_assert(std::is_same_v<Entry, float(__stdcall*)(float)>);
    const game::Replacement r = JSRF_REPLACE_STDCALL(0x00012360, halve, "D9442404D8");
    CHECK(std::string(r.name) == "halve");
    CHECK(r.convention == game::Convention::Stdcall);
    CHECK(r.returns == game::Returns::Float);
    CHECK(r.arg_dwords == 1);
    CHECK_FALSE(r.takes_pointers);
    CHECK(reinterpret_cast<Entry>(const_cast<void*>(r.function))(3.0f) == 1.5f);
}

TEST_CASE("bindings: a portable method bound as thiscall takes `this` in ECX, ignores EDX and pops its arguments") {
    using Entry = decltype(&game::detail::Thiscall<&add_twice>::entry);
    static_assert(std::is_same_v<Entry, int(__fastcall*)(Counter*, uint32_t, int, int)>);
    const game::Replacement r = JSRF_REPLACE_THISCALL(0x000123A0, add_twice, "8B4424048B");
    CHECK(std::string(r.name) == "add_twice");
    CHECK(r.convention == game::Convention::Fastcall);   // the entry's own convention: thiscall's layout
    CHECK(r.arg_dwords == 4);                             // ECX, EDX and two stack dwords
    CHECK(r.takes_pointers);
    CHECK(r.ab_entry ==
          reinterpret_cast<const void*>(&game::detail::Ab<&game::detail::Thiscall<&add_twice>::entry>::entry));
    Counter counter{10};
    bool balanced = false;
    CHECK(call_as_thiscall(r.function, &counter, 3, 4, &balanced) == 34);
    CHECK(counter.total == 17);
    CHECK(balanced);
}
