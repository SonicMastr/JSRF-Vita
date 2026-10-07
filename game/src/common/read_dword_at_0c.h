#pragma once
// A function the linker folded (identical COMDAT folding, spec M12-D8): one body that serves unrelated classes, named
// for its shape. It lies among the progress object's methods (game/src/progress/), but not every caller passes that
// object.
#include <cstdint>

namespace game::common {

// 0x00039CA0 (MOV EAX,[ECX+0xC]; RET), __thiscall with no stack arguments, so fastcall: the dword at +0xC.
// Callers: 0x0007C560 passes the progress object 0x001EFFB0 (its value_0c); 0x00074C70 passes the object at its
// +0x44, whose own methods (0x0006A770) use another layout.
uint32_t read_dword_at_0c(const void* object);

}  // namespace game::common
