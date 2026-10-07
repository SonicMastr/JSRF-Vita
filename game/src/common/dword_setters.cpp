// Folded setters (game/src/common/dword_setters.h): MOV EAX,[ESP+4]; MOV [ECX+offset],EAX; RET 4.
#include "common/dword_setters.h"

#include <cstring>

namespace game::common {

void set_dword_at_44(uint8_t* object, uint32_t value) {
    std::memcpy(object + 0x44, &value, 4);
}

void set_dword_at_48(uint8_t* object, uint32_t value) {
    std::memcpy(object + 0x48, &value, 4);
}

}  // namespace game::common
