// A folded getter (spec M12-D8): see read_dword_at_0c.h.
#include "common/read_dword_at_0c.h"

#include <cstring>

namespace game::common {

uint32_t read_dword_at_0c(const void* object) {
    uint32_t value;
    std::memcpy(&value, static_cast<const uint8_t*>(object) + 0xC, sizeof value);
    return value;
}

}  // namespace game::common
