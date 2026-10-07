// The folded list removal 0x00039A40 (spec M12-D8).
#include "common/list_at_0c.h"

#include "crt/malloc.h"
#include "game/global.h"

namespace game::common {

// 0x00039A40: *link = next; the next node takes the link, or (the node was the last) the list's tail goes back to it;
// then the node is freed (0x0004A900, the _free thunk).
void remove_node_of_list_at_0c(ListAt0C* self, xmem::GuestAddr node) {
    NodeLinks44& links = global<NodeLinks44>(node);
    global<xmem::GuestAddr>(links.link) = links.next;
    if (links.next != 0) global<NodeLinks44>(links.next).link = links.link;
    else self->tail = links.link;
    crt::free(node);
}

}  // namespace game::common
