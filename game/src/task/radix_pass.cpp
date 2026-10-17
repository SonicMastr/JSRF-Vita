// The sort list's radix pass (task.h): 0x00012A20, one pass of a least-significant-digit radix sort over the task
// manager's sort list, which 0x000131A0 runs four times (shifts 0, 8, 16, 24) to order the list by key, descending.
#include <cstddef>
#include <cstdint>
#include <cstring>

#include "task/task.h"

namespace game::task {
namespace {

using xmem::GuestAddr;

// The dword at a guest address, copied as bytes. A node may be anywhere the game put its task, and every link the
// pass follows or stores (a bucket's or the list's last link) names a node's sort_next as often as a manager field,
// so the pass reads and writes them all as x86's MOV does, with no alignment.
uint32_t load(GuestAddr address) {
    uint32_t value;
    std::memcpy(&value, xmem::host<uint8_t>(address), sizeof value);
    return value;
}
void store(GuestAddr address, uint32_t value) {
    std::memcpy(xmem::host<uint8_t>(address), &value, sizeof value);
}

constexpr uint32_t kKey = uint32_t(offsetof(SortNode, sort_key));    // +0x14
constexpr uint32_t kNext = uint32_t(offsetof(SortNode, sort_next));  // +0x40

}  // namespace

void radix_pass_descending(TaskManager* self, uint32_t shift) {
    // 0x00012A25-0x00012A40: empty the buckets, from 0 up, each head (0) before its last link (&head).
    const GuestAddr heads = xmem::guest(&self->bucket_first[0]);
    for (uint32_t bucket = 0; bucket < kSortBuckets; ++bucket) {
        self->bucket_first[bucket] = 0;
        self->bucket_last_link[bucket] = heads + bucket * 4;
    }

    // 0x00012A42-0x00012A7D: move each node, in list order, to the end of its bucket. SHR EAX,CL shifts by CL's low
    // five bits. The node is linked in (the bucket's last link gets its address) before its own link is read and
    // cleared, and the bucket's last link becomes that cleared link: so equal bytes keep their order.
    const uint32_t count = shift & 31;
    GuestAddr node = self->sort_first;   // read once, before the loop
    while (node != 0) {
        const uint32_t bucket = (load(node + kKey) >> count) & 0xFF;
        store(self->bucket_last_link[bucket], node);
        const GuestAddr link = node + kNext;
        node = load(link);
        store(link, 0);
        self->bucket_last_link[bucket] = link;
    }

    // 0x00012A7F-0x00012AB4: empty the sort list (head 0, last link &head), then append each non-empty bucket from 255
    // down to 0: the list's last link gets the bucket's first node, and becomes the bucket's last link. The list's last
    // link is read again for every bucket, as the original reads [EDI+0x7FB0].
    self->sort_first = 0;
    self->sort_last_link = xmem::guest(&self->sort_first);
    for (uint32_t i = 0; i < kSortBuckets; ++i) {
        const uint32_t bucket = kSortBuckets - 1 - i;
        const GuestAddr first = self->bucket_first[bucket];
        if (first == 0) continue;
        store(self->sort_last_link, first);
        self->sort_last_link = self->bucket_last_link[bucket];
    }
}

}  // namespace game::task
