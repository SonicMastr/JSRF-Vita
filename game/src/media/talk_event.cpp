// The media loader's talk-event handlers (type 8): the talk table lookup 0x00038860, begin 0x00038460, get 0x00038B50
// and release 0x00038B90. The loader keeps its talk events in a doubly linked list at +0x1584; begin, get and release
// find an event by walking it from the head through the address of the link that points at each event, as the original
// does (LEA ESI,[EBX+0x1584], then LEA ESI,[EAX+0xD0]).
#include <cstddef>
#include <cstring>

#include "common/read_dword_at_0.h"
#include "crt/malloc.h"
#include "game/global.h"
#include "media/media.h"
#include "xapi/virtual_memory.h"

namespace game::media {
namespace {

TalkEvent& event_at(xmem::GuestAddr address) {
    return global<TalkEvent>(address);
}

// The link that points at the event `id` (the head, or a predecessor's next), or the null link that ends the list.
xmem::GuestAddr* find_link(Loader* self, int32_t id) {
    xmem::GuestAddr* link = &self->talk_events;
    while (*link != 0) {
        TalkEvent& event = event_at(*link);
        if (event.id == id) break;
        link = &event.next;
    }
    return link;
}

}  // namespace

// 0x00038860. The loop compares the id before it reads the next entry's id, and ends at an id of -1 (CMP ECX,-1), so
// -1 never matches; an id not found returns 0 (XOR EAX,EAX at 0x00038887), as the first entry does.
uint32_t talk_table_index(int32_t id) {
    xmem::GuestAddr entry = kTalkTable;
    uint32_t index = 0;
    while (global<TalkEntry>(entry).id != -1) {
        if (global<TalkEntry>(entry).id == id) return index;
        entry += uint32_t(sizeof(TalkEntry));
        ++index;
    }
    return 0;
}

// 0x00038460. A new event is malloc'd (0x0004A8F0, the _malloc thunk), stored in the null link, cleared with REP STOSD
// (0x37 dwords), given id -1 and linked after the last event. Then both paths compare the event's id with `id`: a known
// event (or a new one when `id` is -1) is done (state 9), a new one starts loading. The language is the first dword of
// 0x001FC724, read through 0x00043700.
uint32_t talk_begin(Loader* self, int32_t id) {
    xmem::GuestAddr* link = &self->talk_events;
    xmem::GuestAddr previous = 0;
    while (*link != 0 && event_at(*link).id != id) {
        previous = *link;
        link = &event_at(*link).next;
    }
    if (*link == 0) {
        const xmem::GuestAddr created = crt::malloc(uint32_t(sizeof(TalkEvent)));
        *link = created;
        std::memset(&event_at(created), 0, sizeof(TalkEvent));
        event_at(*link).id = -1;
        if (previous != 0) {
            event_at(previous).next = *link;
            event_at(*link).previous = previous;
        }
    }
    self->talk_id = id;
    TalkEvent& event = event_at(*link);
    if (event.id == id) {
        self->talk_state = kTalkDone;
        return 1;
    }
    event.loading = 1;
    event.id = id;
    self->talk_id = id;
    self->language = common::read_dword_at_0(&global<uint32_t>(kLanguage));
    self->talk_substate = 0;
    self->talk_state = kTalkStart;
    return 1;
}

// 0x00038B50. The original finds the link first, then tests `part` (MOV EAX,[ESP+8]; TEST EAX,EAX): any part but 0
// returns 0. The link's value is the event, or 0 when the list holds no event `id`.
xmem::GuestAddr talk_get(Loader* self, int32_t id, uint32_t part, uint32_t /*unused*/) {
    const xmem::GuestAddr* link = find_link(self, id);
    if (part != 0) return 0;
    return *link;
}

namespace {

// The blocks an event holds, freed in the original's order (each free changes the heap, so the order is part of the
// heap's state): the file (VirtualFree with MEM_RELEASE, then the field cleared), buffer_table's blocks and the table,
// each buffer table's blocks and the table, then the five groups of buffers in the order 4, 2, 1, 0, 3 (0x00038C7B:
// +0x70, +0x48, +0x34, +0x20, +0x5C). Every count and table address is re-read for each step, as the loops' memory
// operands are.
void free_blocks(xmem::GuestAddr address) {
    TalkEvent& event = event_at(address);
    if (event.file != 0) {
        xapi::virtual_free(event.file, 0, xapi::kMemRelease);
        event.file = 0;
    }
    // buffer_table's length is counts[table_count_index], read as [EBX + index*4 + 0xC] for any index.
    const auto table_length = [address]() {
        return global<uint32_t>(address + uint32_t(offsetof(TalkEvent, counts)) +
                                event_at(address).table_count_index * 4);
    };
    if (event.buffer_table != 0) {
        for (uint32_t i = 0; i < table_length(); ++i) {
            const xmem::GuestAddr block = global<xmem::GuestAddr>(event.buffer_table + i * 4);
            if (block != 0) crt::free(block);
        }
        crt::free(event.buffer_table);
    }
    for (uint32_t t = 0; t < 5; ++t) {
        if (event.buffer_tables[t] == 0) continue;
        for (uint32_t i = 0; i < event.counts[t]; ++i) {
            const xmem::GuestAddr block = global<xmem::GuestAddr>(event.buffer_tables[t] + i * 4);
            if (block != 0) crt::free(block);
        }
        crt::free(event.buffer_tables[t]);
    }
    constexpr uint32_t kGroupOrder[5] = {4, 2, 1, 0, 3};
    for (const uint32_t group : kGroupOrder) {
        for (uint32_t i = 0; i < 5; ++i) {
            if (event.buffers[group][i] != 0) crt::free(event.buffers[group][i]);
        }
    }
}

}  // namespace

// 0x00038B90. After freeing the event's blocks it unlinks the event from its neighbours, then frees it. The head moves
// on only when the event was the head: the original reads the head (and the head's next) after the unlink and takes
// one of four paths, which come to this; the event's next is read before the free.
void talk_release(Loader* self, int32_t id) {
    const xmem::GuestAddr address = *find_link(self, id);
    if (address == 0) return;
    free_blocks(address);
    TalkEvent& event = event_at(address);
    if (event.next != 0) event_at(event.next).previous = event.previous;
    if (event.previous != 0) event_at(event.previous).next = event.next;
    if (self->talk_events == address) {
        const xmem::GuestAddr next = event.next;
        crt::free(address);
        self->talk_events = next;
    } else {
        crt::free(address);
    }
}

}  // namespace game::media
