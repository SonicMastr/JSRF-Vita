// The sort list around its radix pass (task.h; plan M18 T6.5): emptying it (0x000129D0), reading its head
// (0x000129F0), appending a task (0x00012A00) and sorting it (0x000131A0). The draw walk 0x000110A0 and its four
// siblings (0x000112D0, 0x00011500, 0x00011730, 0x00011960) are their only callers.
#include <cstddef>
#include <cstdint>
#include <cstring>

#include "task/task.h"

namespace game::task {
namespace {

using xmem::GuestAddr;

// A dword at a guest address, written as bytes: the list's last link names a node's sort_next as often as the
// manager's sort_first, and a node may be anywhere the game put its task (as radix_pass.cpp reads them).
void store(GuestAddr address, uint32_t value) {
    std::memcpy(xmem::host<uint8_t>(address), &value, sizeof value);
}

constexpr uint32_t kNext = uint32_t(offsetof(SortNode, sort_next));   // +0x40
constexpr uint32_t kFirst = uint32_t(offsetof(TaskManager, sort_first));   // +0x7FAC

}  // namespace

void clear_sort_list(TaskManager* self) {
    // 0x000129D0: MOV [ECX+0x7FAC],0; MOV EAX,[0x0022FCE0]; ADD EAX,0x7FAC; MOV [ECX+0x7FB0],EAX. The last link is
    // the sort_first of the manager the global names, read after the store; the game passes that manager in ECX.
    self->sort_first = 0;
    self->sort_last_link = xmem::guest(&manager()) + kFirst;
}

GuestAddr first_sorted(TaskManager* self) {
    return self->sort_first;   // 0x000129F0: MOV EAX,[ECX+0x7FAC]
}

void append_sorted(TaskManager* self, SortNode* node) {
    // 0x00012A00: LEA EAX,[EDX+0x40]; MOV [EAX],0; MOV ESI,[ECX+0x7FB0]; MOV [ESI],EDX; MOV [ECX+0x7FB0],EAX. The
    // clear comes first, so a node appended twice running (its own sort_next is the last link) ends linked to itself.
    const GuestAddr address = xmem::guest(node);
    store(address + kNext, 0);
    store(self->sort_last_link, address);
    self->sort_last_link = address + kNext;
}

void sort_descending(TaskManager* self) {
    // 0x000131A0: PUSH 0 / 8 / 0x10 / 0x18; MOV ECX,ESI; CALL 0x00012A20, the low byte first, so each later pass
    // orders by a higher byte and keeps the order of equal ones.
    radix_pass_descending(self, 0);
    radix_pass_descending(self, 8);
    radix_pass_descending(self, 16);
    radix_pass_descending(self, 24);
}

}  // namespace game::task
