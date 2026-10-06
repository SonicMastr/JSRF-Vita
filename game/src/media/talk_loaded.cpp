// The talk events' is_loaded handler (type 8, the table 0x001EC178's slot at 0x001EC198): 0x00038B10. Discovery found it
// after round 1 (it follows 0x00038890's switch table, spec M12-D2).
#include <cstddef>

#include "game/global.h"
#include "game/kernel.h"
#include "media/media.h"

namespace game::media {

// 0x00038B10, thiscall (RET 4). The walk is talk_begin's: from the list head (ADD ECX,0x1584), through each event's
// next field (LEA ECX,[EAX+0xD0]), until the link is null or its event's id (CMP [EAX],EDX, a whole dword) is `id`.
// Then MOV EAX,[ECX]; MOV EDX,[EAX+0xCC]: the event's loading flag, read even when the link is null, which faults on
// the Xbox; no correct caller asks about an event it has not begun. The result is SETE: 1 when loading is 0.
uint32_t talk_is_loaded(Loader* self, int32_t id) {
    xmem::GuestAddr link = xmem::guest(&self->talk_events);
    while (global<xmem::GuestAddr>(link) != 0) {
        const TalkEvent& event = global<TalkEvent>(global<xmem::GuestAddr>(link));
        if (event.id == id) break;
        link = global<xmem::GuestAddr>(link) + uint32_t(offsetof(TalkEvent, next));
    }
    const xmem::GuestAddr event = global<xmem::GuestAddr>(link);
    if (event == 0) unreachable("0x00038B10: the talk event is not in the list (the original reads [0 + 0xCC])");
    return global<TalkEvent>(event).loading == 0 ? 1 : 0;
}

}  // namespace game::media
