#pragma once
// The game's data loader (spec M12 §3, S1 0x00038000-0x00040540): the object that loads the game's media by data type,
// and, in the same source file, the zone list at 0x001EFC74.
//
// The data loader is subsystem 7 of the game's task manager: 0x000256A0 and its siblings fetch it with 0x000128C0(7)
// on the object at *0x0022FCE0 and call one of five tables of 33 handlers, indexed by data type, with ECX = the loader:
//   0x001EC068  begin(argument)          (from 0x00025390, which records the type at +0x48 and the argument at +0x4C)
//   0x001EC0F0  load step()              (polled until the type is loaded)
//   0x001EC178  is_loaded(unused)        (0x000256C0)
//   0x001EC200  get(a, b, c)             (0x00025700: a pointer to the loaded data, or 0)
//   0x001EC288  release(argument)        (0x00025740; no caller reads its result)
// Each type keeps its state in its own fields of the loader. This file holds four types' handlers:
//   type  8, talk events (D:\Media\Event\TalkEvent\, loaded by 0x00038890): begin 0x00038460, get 0x00038B50, release
//            0x00038B90, and the talk table lookup 0x00038860;
//   type 20, the title (A:\Media\Title\Title?.dat/.bin and playdemo%02d.dat, loaded by 0x00039410): begin 0x00038EB0,
//            is_loaded 0x00038ED0, get 0x00038EE0, and the .bin parser 0x00038F10;
//   type 22, the logo (A:\Media\Title\Logo?.dat, loaded by 0x00039850): begin 0x00039740, is_loaded 0x00039760,
//            get 0x00039770;
//   type 24, the graffiti mark textures (A:\Media\Mark\TEX\grf_0_NN.grf, 175 names at 0x001EF988, loaded by
//            0x00038DF0): begin 0x00038DA0, is_loaded 0x00038DC0, get 0x00038DD0, release 0x00038E90.
// The handlers are __thiscall methods of the loader; those with no stack arguments bind with JSRF_REPLACE_FASTCALL,
// the rest with JSRF_REPLACE_THISCALL (spec M12-D4). Every handler pops its arguments, used or not (RET 4 or RET 0xC).
//
// The zone list (vtable 0x001CA168, a static object at 0x001EFC74) keeps two lists: zones, each a volume bounded by six
// planes with settings, and probes, each a point that every frame takes the settings of the first zone it lies in
// (0x00039A80, called from the game loop 0x000123E0). The stage code 0x000585E0 adds and removes the zones from its
// loaded records; 0x00084200 adds a probe and keeps it at +0x3C4 of the object it builds, and 0x0007E830 removes it.
//
// Fields no decompiled function touches are padding (spec M12-D8). Pointers inside guest structures are guest
// addresses.
#include <xmem/guest.h>

#include <cstddef>
#include <cstdint>

#include "vector3.h"

namespace game::media {

// --- Globals ---
constexpr xmem::GuestAddr kTalkTable = 0x001EEB68;    // TalkEntry[], ended by an id of -1
constexpr xmem::GuestAddr kLanguage = 0x001FC724;     // an object whose first dword is the language (0 to 5): the
                                                      // title and logo file names are indexed by it (0x001EFC44,
                                                      // 0x001EFC5C), and 0x00038890 passes it to 0x00038530
constexpr xmem::GuestAddr kZoneList = 0x001EFC74;     // the zone list (ZoneList)
constexpr xmem::GuestAddr kZoneListVtable = 0x001CA168;   // its vtable: one slot, the deleting destructor 0x00039B30

// --- Type 8: talk events ---

// An entry of the talk table at 0x001EEB68: the event's id, its file name, and a value 0x00038890 stores in the event.
struct TalkEntry {
    int32_t id;              // -1 ends the table
    xmem::GuestAddr name;
    uint32_t value;
};
static_assert(sizeof(TalkEntry) == 12, "0x00038860 steps through the table by 12 bytes");

// A talk event: a node of the loader's list at +0x1584, 0xDC bytes from malloc (0x00038460), zeroed on creation.
struct TalkEvent {
    int32_t id;                         // +0x00: -1 until begin sets it
    uint32_t table_count_index;         // +0x04: which of counts[] is buffer_table's length
    uint8_t unknown_0x08[4];
    uint32_t counts[5];                 // +0x0C: buffer_tables[i]'s length
    xmem::GuestAddr buffers[5][5];      // +0x20: blocks from malloc, each freed when non-null
    xmem::GuestAddr buffer_tables[5];   // +0x84: arrays of counts[i] blocks from malloc
    uint8_t unknown_0x98[0xC];
    xmem::GuestAddr buffer_table;       // +0xA4: an array of counts[table_count_index] blocks from malloc
    uint8_t unknown_0xA8[0x24];
    uint32_t loading;                   // +0xCC: 1 from begin until 0x00038890 has loaded it
    xmem::GuestAddr next;               // +0xD0
    xmem::GuestAddr previous;           // +0xD4
    xmem::GuestAddr file;               // +0xD8: the loaded file, from XAPI's VirtualAlloc
};
static_assert(offsetof(TalkEvent, table_count_index) == 0x04);
static_assert(offsetof(TalkEvent, counts) == 0x0C);
static_assert(offsetof(TalkEvent, buffers) == 0x20);
static_assert(offsetof(TalkEvent, buffer_tables) == 0x84);
static_assert(offsetof(TalkEvent, buffer_table) == 0xA4);
static_assert(offsetof(TalkEvent, loading) == 0xCC);
static_assert(offsetof(TalkEvent, next) == 0xD0);
static_assert(offsetof(TalkEvent, previous) == 0xD4);
static_assert(offsetof(TalkEvent, file) == 0xD8);
static_assert(sizeof(TalkEvent) == 0xDC, "0x00038460 mallocs 0xDC bytes and clears 0x37 dwords");

// The talk state's values that begin sets (0x00038890 steps through 1 to 4 and ends at 9).
constexpr uint32_t kTalkStart = 0;
constexpr uint32_t kTalkDone = 9;

// --- The data loader ---

struct Loader {
    uint8_t unknown_0x0000[0x74C];
    uint32_t language;                      // +0x074C: the language when the current talk event began
    uint8_t unknown_0x0750[0x156C - 0x750];
    uint32_t talk_state;                    // +0x156C: 0x00038890's step (kTalkStart to kTalkDone)
    uint8_t unknown_0x1570[8];
    int32_t talk_id;                        // +0x1578: the current talk event's id
    uint32_t talk_substate;                 // +0x157C
    uint8_t unknown_0x1580[4];
    xmem::GuestAddr talk_events;            // +0x1584: the first TalkEvent
    uint8_t unknown_0x1588[0x174C - 0x1588];
    xmem::GuestAddr title_objects;          // +0x174C: what get(_, 0, _) returns the address of
    uint8_t unknown_0x1750[4];
    xmem::GuestAddr title_section0;         // +0x1754: section 0's items (title_section0_count addresses, from malloc)
    uint32_t title_section0_count;          // +0x1758
    uint8_t unknown_0x175C[8];
    xmem::GuestAddr title_section1;         // +0x1764: section 1's items, each relocated (relocate_parts)
    uint32_t title_section1_count;          // +0x1768
    uint8_t unknown_0x176C[4];
    uint32_t title_loaded;                  // +0x1770
    uint32_t title_state;                   // +0x1774: 0x00039410's step (0 to 6)
    uint8_t unknown_0x1778[4];
    uint32_t title_demo;                    // +0x177C: the play demo (0x00039260 fills it); get(_, 1, _) returns its
                                            // address
    uint8_t unknown_0x1780[0x17E0 - 0x1780];
    uint32_t logo_parts[2];                 // +0x17E0: what get(i, _, _) returns
    uint32_t logo_parts_loaded;             // +0x17E8: 2 when the logo is loaded
    uint32_t logo_state;                    // +0x17EC: 0x00039850's step (0 to 2)
    uint8_t unknown_0x17F0[0x1874 - 0x17F0];
    xmem::GuestAddr mark_file;              // +0x1874: the loaded .grf file, from XAPI's VirtualAlloc
    uint32_t mark_loaded;                   // +0x1878
    uint32_t mark_index;                    // +0x187C: which of the 175 names at 0x001EF988
    uint32_t mark_state;                    // +0x1880: 0x00038DF0's step (0 to 2)
};
static_assert(offsetof(Loader, language) == 0x074C);
static_assert(offsetof(Loader, talk_state) == 0x156C);
static_assert(offsetof(Loader, talk_id) == 0x1578);
static_assert(offsetof(Loader, talk_substate) == 0x157C);
static_assert(offsetof(Loader, talk_events) == 0x1584);
static_assert(offsetof(Loader, title_objects) == 0x174C);
static_assert(offsetof(Loader, title_section0) == 0x1754);
static_assert(offsetof(Loader, title_section0_count) == 0x1758);
static_assert(offsetof(Loader, title_section1) == 0x1764);
static_assert(offsetof(Loader, title_section1_count) == 0x1768);
static_assert(offsetof(Loader, title_loaded) == 0x1770);
static_assert(offsetof(Loader, title_state) == 0x1774);
static_assert(offsetof(Loader, title_demo) == 0x177C);
static_assert(offsetof(Loader, logo_parts) == 0x17E0);
static_assert(offsetof(Loader, logo_parts_loaded) == 0x17E8);
static_assert(offsetof(Loader, logo_state) == 0x17EC);
static_assert(offsetof(Loader, mark_file) == 0x1874);
static_assert(offsetof(Loader, mark_loaded) == 0x1878);
static_assert(offsetof(Loader, mark_index) == 0x187C);
static_assert(offsetof(Loader, mark_state) == 0x1880);

// Type 8 (talk_event.cpp).
// 0x00038860 (cdecl: id): the index of `id` in the talk table, or 0 when it is not there (the same as the first entry).
uint32_t talk_table_index(int32_t id);
// 0x00038460 (thiscall: id, RET 4): finds the talk event `id`, or appends a new zeroed one, and makes it current. A
// known event needs no loading (talk_state kTalkDone); a new one starts at kTalkStart with the current language.
// Returns 1.
uint32_t talk_begin(Loader* self, int32_t id);
// 0x00038B50 (thiscall: id, part, unused; RET 0xC): the talk event `id` for part 0, or 0.
xmem::GuestAddr talk_get(Loader* self, int32_t id, uint32_t part, uint32_t unused);
// 0x00038B90 (thiscall: id, RET 4): frees the talk event `id` and every block it holds, and unlinks it.
void talk_release(Loader* self, int32_t id);
// 0x00038B10 (thiscall: id, RET 4; talk_loaded.cpp): 1 when the talk event `id` is loaded (its loading flag is 0),
// else 0. An id the list does not hold stops the program: the original reads the null link's event.
uint32_t talk_is_loaded(Loader* self, int32_t id);

// Type 20 (title.cpp).
// 0x00038EB0 (thiscall: unused, RET 4): title_state = 0. Returns 1.
uint32_t title_begin(Loader* self, uint32_t unused);
// 0x00038ED0 (thiscall: unused, RET 4): title_loaded.
uint32_t title_is_loaded(Loader* self, uint32_t unused);
// 0x00038EE0 (thiscall: unused, which, unused; RET 0xC): once loaded, the address of title_objects (which 0) or of
// title_demo (which 1); 0 otherwise.
xmem::GuestAddr title_get(Loader* self, uint32_t unused1, uint32_t which, uint32_t unused3);
// 0x00038F10 (thiscall: file, RET 4): reads the title's .bin file (at guest address `file`) into title_section0 and
// title_section1.
void title_parse(Loader* self, xmem::GuestAddr file);

// Type 22 (logo.cpp).
// 0x00039740 (thiscall: unused, RET 4): logo_state = 2 (done) when both parts are loaded, else 0. Returns 1.
uint32_t logo_begin(Loader* self, uint32_t unused);
// 0x00039760 (thiscall: unused, RET 4): 1 when both parts are loaded, else 0.
uint32_t logo_is_loaded(Loader* self, uint32_t unused);
// 0x00039770 (thiscall: index, unused, unused; RET 0xC): logo_parts[index] once loaded, else 0.
uint32_t logo_get(Loader* self, uint32_t index, uint32_t unused2, uint32_t unused3);

// Type 24 (mark.cpp).
// 0x00038DA0 (thiscall: index, RET 4): starts loading mark texture file `index`. Returns 1.
uint32_t mark_begin(Loader* self, uint32_t index);
// 0x00038DC0 (thiscall: unused, RET 4): mark_loaded.
uint32_t mark_is_loaded(Loader* self, uint32_t unused);
// 0x00038DD0 (thiscall: three unused, RET 0xC): the address of mark_file once loaded, else 0.
xmem::GuestAddr mark_get(Loader* self, uint32_t unused1, uint32_t unused2, uint32_t unused3);
// 0x00038E90 (thiscall: unused, RET 4): mark_loaded = 0, and VirtualFree(mark_file, 0, MEM_RELEASE)'s result.
uint32_t mark_release(Loader* self, uint32_t unused);

// --- Relocated part tables (relocate.cpp) ---

// The header 0x0006EA40 relocates: a byte count at +1 and, at +4, the offset of `count` 16-byte parts. Offsets are
// relative to the header; relocation turns them into guest addresses.
struct PartTableHeader {
    uint8_t unknown_0x00;
    uint8_t part_count;           // +0x01
    uint8_t unknown_0x02[2];
    xmem::GuestAddr parts;        // +0x04
};
static_assert(offsetof(PartTableHeader, part_count) == 0x01);
static_assert(offsetof(PartTableHeader, parts) == 0x04);
struct Part {
    uint32_t unknown_0x00;
    xmem::GuestAddr offsets[3];   // +0x04
};
static_assert(sizeof(Part) == 16, "0x0006EA40 steps through the parts by 16 bytes");

// 0x0006EA40 (stdcall: header, RET 4): adds the header's address to its parts offset and to each part's three offsets.
// Outside S1, but title_parse calls it; 15 other loaders do too. No caller reads EAX.
void relocate_parts(PartTableHeader* header);

// --- The zone list (zones.cpp, volume.cpp) ---

// Six planes, each a point on it and its normal; a point is inside when it is on no plane's outer side.
struct Volume {
    Vector3 plane_points[6];    // +0x00
    Vector3 plane_normals[6];   // +0x48
};
static_assert(sizeof(Volume) == 0x90);

// What a zone hands to the probes inside it: copied as bits, never computed with.
struct ZoneSettings {
    uint32_t a;          // +0x00
    uint32_t b[3];       // +0x04
    uint32_t c[8];       // +0x10
    uint32_t d;          // +0x30
};
static_assert(sizeof(ZoneSettings) == 0x34);

// The record a zone is made from: an element of an array the stage code loads (0xCC bytes apart, 0x00059FBC).
struct ZoneSource {
    Volume volume;               // +0x00
    uint32_t a;                  // +0x90
    uint32_t d;                  // +0x94
    uint8_t unknown_0x98[8];
    uint32_t b[3];               // +0xA0
    uint32_t c[8];               // +0xAC
};
static_assert(offsetof(ZoneSource, a) == 0x90);
static_assert(offsetof(ZoneSource, d) == 0x94);
static_assert(offsetof(ZoneSource, b) == 0xA0);
static_assert(offsetof(ZoneSource, c) == 0xAC);
static_assert(sizeof(ZoneSource) == 0xCC);

// A zone: 0xCC bytes from malloc (0x00039920).
struct Zone {
    Volume volume;                 // +0x00
    ZoneSettings settings;         // +0x90
    xmem::GuestAddr link;          // +0xC4: the address of the dword that points at this zone
    xmem::GuestAddr next;          // +0xC8
};
static_assert(offsetof(Zone, settings) == 0x90);
static_assert(offsetof(Zone, link) == 0xC4);
static_assert(offsetof(Zone, next) == 0xC8);
static_assert(sizeof(Zone) == 0xCC, "0x00039920 mallocs 0xCC bytes");

// A probe: 0x4C bytes from malloc (0x00039A10), which sets only next; the caller fills in the position.
struct Probe {
    Vector3 position;              // +0x00
    uint32_t inside;               // +0x0C: whether the last update found a zone around position
    ZoneSettings settings;         // +0x10: that zone's settings
    xmem::GuestAddr link;          // +0x44: the address of the dword that points at this probe
    xmem::GuestAddr next;          // +0x48
};
static_assert(offsetof(Probe, inside) == 0x0C);
static_assert(offsetof(Probe, settings) == 0x10);
static_assert(offsetof(Probe, link) == 0x44);
static_assert(offsetof(Probe, next) == 0x48);
static_assert(sizeof(Probe) == 0x4C, "0x00039A10 mallocs 0x4C bytes");

// Each list is a head and the address of the last link (the head itself when empty), so appending is one store.
struct ZoneList {
    xmem::GuestAddr vtable;        // +0x00: kZoneListVtable
    xmem::GuestAddr zones;         // +0x04
    xmem::GuestAddr zones_tail;    // +0x08: initially 0x001EFC78 (the XBE's data)
    xmem::GuestAddr probes;        // +0x0C
    xmem::GuestAddr probes_tail;   // +0x10: initially 0x001EFC80
};
static_assert(offsetof(ZoneList, zones) == 0x04);
static_assert(offsetof(ZoneList, zones_tail) == 0x08);
static_assert(offsetof(ZoneList, probes) == 0x0C);
static_assert(offsetof(ZoneList, probes_tail) == 0x10);
static_assert(sizeof(ZoneList) == 0x14, "the static constructor 0x0018C990 sets the vtable; 0x001EFC88 is another "
                                        "global");

// 0x0004A6F0 (cdecl: point, volume): 1 when `point` is inside `volume`, else 0 (the original's EAX; every caller tests
// it whole). Outside S1, but update_probes calls it; 35 other sites do too.
uint32_t point_in_volume(const Vector3* point, const Volume* volume);

// 0x00039920 (thiscall: source, RET 4): a new zone made from `source`, appended to the zones. Returns it.
xmem::GuestAddr add_zone(ZoneList* self, const ZoneSource* source);
// 0x000399C0 (thiscall: zone, RET 4): unlinks `zone` and frees it.
void remove_zone(ZoneList* self, xmem::GuestAddr zone);
// 0x00039A10 (thiscall, no arguments): a new probe (only next set), appended to the probes. Returns it.
xmem::GuestAddr add_probe(ZoneList* self);
// 0x00039A80 (thiscall, no arguments): for each probe, inside and settings from the first zone around its position.
void update_probes(ZoneList* self);
// 0x00039B30 (thiscall: flags, RET 4): the deleting destructor. Puts the vtable back and frees the object when bit 0
// of flags is set. Returns self.
xmem::GuestAddr destroy_zone_list(ZoneList* self, uint32_t flags);

}  // namespace game::media
