// The folded read 0x00043700 (spec M12-D8).
#include "common/read_dword_at_0.h"

namespace game::common {

// 0x00043700: MOV EAX,[ECX]; RET.
uint32_t read_dword_at_0(const uint32_t* self) {
    return *self;
}

}  // namespace game::common
