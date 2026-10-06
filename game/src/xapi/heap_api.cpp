// XAPI's heap functions over the process heap (spec M11 §4 item 7).
#include "game/global.h"
#include "xapi/heap.h"

namespace game::xapi {

// 0x0014A838: MOV EAX, [0x0027DCD4]; RET.
xmem::GuestAddr process_heap() {
    return global<xmem::GuestAddr>(kProcessHeap);
}

}  // namespace game::xapi
