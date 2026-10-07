#pragma once
// A function the linker folded (identical COMDAT folding, spec M12-D8): one body serving unrelated classes, named for
// its shape.
#include <cstdint>

namespace game::common {

// 0x00043700 (thiscall, no arguments): MOV EAX,[ECX]; RET. 199 call sites, most with ECX = 0x001FC724 (the language);
// others read the first dword of other objects.
uint32_t read_dword_at_0(const uint32_t* self);

}  // namespace game::common
