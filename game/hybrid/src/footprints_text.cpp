#include "footprints_text.h"

#include <cstddef>

#include "collision/collision.h"
#include "footprints.h"
#include "footprints_support.h"
#include "game/global.h"
#include "progress/progress.h"
#include "task/task.h"
#include "text/text.h"

namespace game::footprints {
namespace {

constexpr uint32_t kSettingsOffset = uint32_t(offsetof(text::TextPrinter, depth));   // +0x4B0F0
constexpr uint32_t kSettingsBytes = uint32_t(offsetof(text::TextPrinter, layer)) - kSettingsOffset;   // to +0x4B130
constexpr uint32_t kEntryBytes = uint32_t(sizeof(text::Checkpoint));

void entries_of(const text::Checkpoints& c, Footprint& out) {
    if (c.count != 0) out.add(c.entries, c.count * kEntryBytes);
}

}  // namespace

void printer_layer(const FootprintCall& call, Footprint& out) {
    text_layer_lists(call, out);
    out.add(call.ecx + kSettingsOffset, kSettingsBytes);
}

void game_printer_layer(const FootprintCall&, Footprint& out) {
    const xmem::GuestAddr printer = task::find_in_game(text::kTextPrinterTask);
    if (printer != 0) printer_layer(FootprintCall{printer, 0, nullptr, 0}, out);
}

void checkpoints_updated(const FootprintCall& call, Footprint& out) {
    const text::Checkpoints& c = *xmem::host<text::Checkpoints>(call.ecx);
    entries_of(c, out);
    if (c.cursor >= c.count) return;
    const xmem::GuestAddr entry = c.entries + c.cursor * kEntryBytes;
    const uint32_t state = xmem::host<text::Checkpoint>(entry)->state;
    if (state != text::kCheckpointWaiting && state != text::kCheckpointCurrent) return;
    const uint32_t collision_entry = entry + text::kCheckpointCollisionEntry;
    collision_entry_added(FootprintCall{collision::kWorld, 0, &collision_entry, 1}, out);
}

void checkpoint_entries(const FootprintCall& call, Footprint& out) {
    entries_of(*xmem::host<text::Checkpoints>(call.ecx), out);
}

void light_constructed(const FootprintCall& call, Footprint& out) {
    task_constructed(call, out);
    object_at_ecx<sizeof(text::Light)>(call, out);
}

void status_bit_set(const FootprintCall& call, Footprint& out) {
    object_at_ecx<sizeof(progress::Progress)>(call, out);
    if (call.stack_count < 1 || call.stack[0] >= 32) return;
    const xmem::GuestAddr manager = global<xmem::GuestAddr>(task::kManagerPointer);
    out.add(manager + uint32_t(offsetof(task::TaskManager, values)) + (call.stack[0] + progress::kStatusValueBase) * 4,
            4);
}

}  // namespace game::footprints
