// The stage's draw passes (stage.h): the dispatcher at 0x00074CB0 calls one per pass number. Each sets the render
// device's cached state through the wrapper at *(0x00251D6C), walks the visible blocks' items and draws their models.
#include <cstring>

#include "game/global.h"
#include "game/guest.h"
#include "stage/device_state.h"
#include "stage/stage.h"

namespace game::stage {
namespace {

StagePart* part_table(StageDraw* self) {
    return self->parts.get();
}

// A model's draw: vtable slot 0x14, thiscall, two zero arguments (0x0006B834: MOV EAX,[ECX]; PUSH 0; PUSH 0;
// CALL [EAX+0x14]).
void draw_model(GuestAddr model) {
    guest::thiscall(guest::virtual_target(model, 0x14), model, {0, 0});
}

// The dword array at `base` of the sky slots (0x0006B6A0): element 5 * current_set + n. The current set is read again
// for every element, as the original does after the model's draw.
uint32_t& sky_slot(StageDraw* self, uint32_t base, uint32_t n) {
    const uint32_t index = 5 * self->current_set + n;   // LEA EDX,[ESI+EAX*4]; ADD EAX,EDX
    return *reinterpret_cast<uint32_t*>(reinterpret_cast<uint8_t*>(self) + base + index * 4);
}

// The mask of the visible blocks (0x0020C6C8): bit n of dword n >> 5. A block index is signed in the originals (JL).
bool block_is_visible(uint32_t block) {
    if (int32_t(block) < 0) return false;
    return (global<uint32_t>(kVisibleBlockMask + (block >> 5) * 4) & (1u << (block & 31))) != 0;
}

// The loop every block pass runs (0x0006B7D5.. and its twins): for each block (the count read again after each, from
// the list the originals reach through [this+0x10]) that is visible, for each of its items (the run read again for
// each item) of `kind`, `action(item)`. The items sit in an array stepped by 0x50.
template <typename Action>
void for_each_visible_item(StageDraw* self, uint32_t kind, Action action) {
    for (uint32_t block = 0; block < self->runs->count; ++block) {
        if (!block_is_visible(block)) continue;
        for (uint32_t i = 0; i < self->runs->runs[block].count; ++i) {
            StageItem* item = self->runs->runs[block].items.get() + i;
            if (item->kind == kind) action(item);
        }
    }
}

// The dword at a guest address, copied as bytes: the pending list's nodes may be anywhere the game put them, and a
// bucket's last link names a node's `next` as often as a field of the stage (as task::radix_pass_descending does).
uint32_t load(GuestAddr address) {
    uint32_t value;
    std::memcpy(&value, xmem::host<uint8_t>(address), sizeof value);
    return value;
}
void store(GuestAddr address, uint32_t value) {
    std::memcpy(xmem::host<uint8_t>(address), &value, sizeof value);
}

}  // namespace

// 0x0006B6A0..0x0006B8ED.
void draw_pass_0(StageDraw* self) {
    const uint32_t saved_138 = global<uint32_t>(kCacheState138);   // EBX, put back after the sky
    set_cached_state(kCacheState124, kDeviceSlot124, 1);
    set_cached_state(kCacheState138, kDeviceSlot138, 0);

    // The sky is drawn from the camera: the current matrix with its translation x, y, z zeroed (0x0006B6F2..0x0006B71C:
    // push, store at ESP+0x18, zero the three dwords at +0x48 (row 3), load).
    matrix::push();
    matrix::Matrix rotation_only;
    matrix::store(&rotation_only);
    rotation_only.m[3][0] = 0;
    rotation_only.m[3][1] = 0;
    rotation_only.m[3][2] = 0;
    matrix::load(&rotation_only);
    for (uint32_t n = 0; n < kSkyModelCount; ++n) {   // 0x0006B723..0x0006B754
        const GuestAddr model = sky_slot(self, kSkyDrawables, n);
        if (model == 0) continue;
        const uint32_t second = sky_slot(self, kSkyState, n);
        const uint32_t first = sky_slot(self, kSkyData, n);
        guest::thiscall(guest::virtual_target(model, 0x14), model, {first, second});
    }
    matrix::pop();

    set_cached_state(kCacheState138, kDeviceSlot138, saved_138);
    set_cached_state(kCacheState124, kDeviceSlot124, 0);
    set_cached_state(kCacheMaterial, kDeviceSlot11C, 0);
    set_cached_state(kCacheState110, kDeviceSlot110, 1);
    for_each_visible_item(self, 0, [self](StageItem* item) {
        matrix::push();
        const StagePart* part = &part_table(self)[item->part];
        if (part->model != 0) {
            set_cached_state(kCacheMaterial, kDeviceSlot11C, part->material);
            // Everything is read again after the device call: the part index, the table and the model.
            draw_model(part_table(self)[item->part].model);
        }
        matrix::pop();
    });
    set_cached_state(kCacheState110, kDeviceSlot110, 0);
}

// 0x0006B8F0..0x0006BA7F.
void draw_pass_1(StageDraw* self) {
    set_cached_state(kCacheMaterial, kDeviceSlot11C, 0);
    set_cached_state(kCacheState124, kDeviceSlot124, 1);
    set_cached_state(kCacheState110, kDeviceSlot110, 1);
    for_each_visible_item(self, 3, [self](StageItem* item) {
        matrix::push();
        const StagePart* part = &part_table(self)[item->part];
        if (part->model != 0) {
            set_cached_state(kCacheMaterial, kDeviceSlot11C, part->material);
            draw_model(part_table(self)[item->part].model);
        }
        matrix::pop();
    });
    set_cached_state(kCacheState110, kDeviceSlot110, 0);
}

// 0x0006BA80..0x0006BB7F.
void draw_pass_11(StageDraw* self) {
    // Slot 0x144 takes (wrapper, 0, -1): 0x0006BA9A..0x0006BAA6 push -1, then 0, then the wrapper.
    if (global<uint32_t>(kCacheState144) != 0xFFFFFFFFu) {
        const GuestAddr wrapper = device_wrapper();
        global<uint32_t>(kCacheState144) = 0xFFFFFFFFu;
        guest::call_stdcall(guest::virtual_target(wrapper, kDeviceSlot144), {wrapper, 0, 0xFFFFFFFFu});
    }
    set_cached_state(kCacheMaterial, kDeviceSlot11C, 0);
    for_each_visible_item(self, 2, [self](StageItem* item) {
        matrix::push();
        matrix::multiply_left(&item->matrix);
        const GuestAddr model = part_table(self)[item->part].model;
        if (model != 0) draw_model(model);
        matrix::pop();
    });
}

// 0x0006A7C0..0x0006A8C9.
void draw_pass_8(StageDraw* self) {
    GuestAddr node_address = self->pending_first;   // ESI, read before the cached material is reset
    set_cached_state(kCacheMaterial, kDeviceSlot11C, 0);
    set_cached_state(kCacheState110, kDeviceSlot110, 1);
    while (node_address != 0) {   // 0x0006A80D: TEST ESI,ESI before the first, and after each
        PendingNode* node = xmem::host<PendingNode>(node_address);
        matrix::push();
        matrix::multiply_left(&node->item->matrix);
        const StagePart* part = &part_table(self)[node->item->part];
        if (part->model != 0) {
            set_cached_state(kCacheMaterial, kDeviceSlot11C, part->material);
            // The model gets the item's dword +0x4C at its +0x5C, then is drawn: the item and the tables are read
            // again before each use, as the original does.
            *xmem::host<uint32_t>(part_table(self)[node->item->part].model + 0x5C) = node->item->dword_0x4C;
            draw_model(part_table(self)[node->item->part].model);
        }
        matrix::pop();
        node_address = node->next;
    }
    set_cached_state(kCacheState110, kDeviceSlot110, 0);
}

// 0x0006A8D0..0x0006A95D.
void sort_pending_pass(StageDraw* self, uint32_t shift) {
    // 0x0006A8D5..0x0006A8F0: empty the buckets, from 0 up: each head 0 and its last link the head's own address.
    for (uint32_t bucket = 0; bucket < kPendingBuckets; ++bucket) {
        self->bucket_first[bucket] = 0;
        self->bucket_last_link[bucket] = xmem::guest(&self->bucket_first[bucket]);
    }
    // 0x0006A8F2..0x0006A927: move each node, in list order, to the end of its bucket: SHR EAX,CL shifts by the low
    // five bits of the shift. The bucket's last link gets the node, then the node's own `next` is read and cleared and
    // becomes the bucket's last link: equal bytes keep their order.
    GuestAddr node = self->pending_first;   // read once, before the loop
    while (node != 0) {
        const uint32_t bucket = (load(node + offsetof(PendingNode, key)) >> (shift & 31)) & 0xFF;
        store(self->bucket_last_link[bucket], node);
        const GuestAddr link = node + offsetof(PendingNode, next);
        node = load(link);
        store(link, 0);
        self->bucket_last_link[bucket] = link;
    }
    // 0x0006A929..0x0006A958: empty the list (head 0, last link its own address), then append each non-empty bucket
    // from 255 down to 0; the list's last link is read again for every bucket.
    self->pending_first = 0;
    self->pending_last_link = xmem::guest(&self->pending_first);
    for (uint32_t i = 0; i < kPendingBuckets; ++i) {
        const uint32_t bucket = kPendingBuckets - 1 - i;
        const GuestAddr first = self->bucket_first[bucket];
        if (first == 0) continue;
        store(self->pending_last_link, first);
        self->pending_last_link = self->bucket_last_link[bucket];
    }
}

// 0x0006A770..0x0006A7B9.
void update_sky_models(StageDraw* self) {
    for (uint32_t n = 0; n < kSkyModelCount; ++n) {
        const GuestAddr data = sky_slot(self, kSkyData, n);
        if (data == 0) continue;
        const uint32_t argument = global<uint32_t>(kSkyModelArguments + n * 4);
        const GuestAddr state_slot = xmem::guest(&sky_slot(self, kSkyState, n));
        // 0x0005E030, cdecl (data, the state's slot, the argument, 0); not decompiled yet.
        guest::call_cdecl(kUpdateSkyModel, {data, state_slot, argument, 0});
    }
}

}  // namespace game::stage
