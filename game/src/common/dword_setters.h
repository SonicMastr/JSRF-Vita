#pragma once
// Functions the linker folded (identical COMDAT folding, spec M12-D8): one body that serves several classes, named for
// its shape. These two were found next to the light (game/src/text/, 0x0003E430 and 0x0003E440).
#include <cstdint>

namespace game::common {

// 0x0003E430 (thiscall, RET 4): the dword at +0x44 = value. Its callers pass the light (0x00013C7E, a colour) and
// tasks found by id (0x0006FD92, 0x00071E5E, 0x00071EEE, 0x00072052, each passing 2). None reads EAX (the value).
void set_dword_at_44(uint8_t* object, uint32_t value);
// 0x0003E440 (thiscall, RET 4): the dword at +0x48 = value. Its one caller (0x00013C73) passes the light. EAX unread.
void set_dword_at_48(uint8_t* object, uint32_t value);

}  // namespace game::common
