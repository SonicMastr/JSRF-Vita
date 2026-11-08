#pragma once
// Spec M19-D8 step 2: the animated task objects (class vtable 0x001CD6E8, 0x21C bytes, constructed by 0x000AD4B0) that the
// update writes (0x000AD7C0) while the overlapped draw thread reads them (its draw method 0x000AD040, the +0xC call of the
// walk, which reads `this` and stores nothing the update reads). The census's 64 words of them are the structure's snapshot
// class: the draw has to see each object as it stood when the update ended, so the game thread copies every live object at the
// post and the walk hands the draw method the copy as `this`.
//
// The objects are found without walking the run list (about 12,400 tasks a tick in the stage): the constructor's slot is wrapped to
// register its `this` (before the constructor runs) and the destructor's to forget it; the post still checks that the object's
// memory is committed and its vtable is the class's, so an object freed without its destructor (a stage unload) is dropped too), on any thread but the draw thread. An address the allocator hands out again is registered again and found once.
#include <cstddef>
#include <cstdint>
#include <string>

namespace native {

// The classes copied (spec M19-D8 step 2). `size` is the _malloc of its creation (Ghidra); `draw` is the walk's +0xC call.
struct SnapshotClass {
    uint32_t vtable, size, constructor, destructor, draw;
    // An object that keeps its records in a second allocation (the draw reads them): the pointer's offset, the offset of the
    // record count and the record size. The post copies count * element bytes too, and points the object's copy at that copy.
    uint32_t array_pointer = 0, array_count = 0, array_element = 0;
    // The draw stores into the object (a state it keeps for the next frame's update): the copy is merged back at the join (below).
    bool merge_back = false;
    // Offsets of fields that hold another copied object's address (a child's parent pointer): the copy's field is aimed at that object's
    // copy, so a function the draw method calls with it reads the copy too. 0 ends the list.
    uint32_t swizzle[4] = {0, 0, 0, 0};
    // Spec M19-D18: the object's model pointers (`model_count` fields from offset `models`), each a model whose world matrices the draw
    // computes and reads while the update computes them too. The copy's fields are aimed at proxies (below). 0: none.
    uint32_t models = 0, model_count = 0;
    // Spec M19-D18: the object's chain pointers (`chain_count` fields from offset `chains`), each a hair or hood chain (kChainVtable)
    // whose root and points the update rewrites while the draw reads them. The copy's fields are aimed at read-only copies (below).
    uint32_t chains = 0, chain_count = 0;
};
// Spec M19-D18: the hair and hood chains (vtable 0x001C454C, 0x118 bytes: 0x0009CCDC's _malloc(0x118), constructor 0x00015420, which
// stores the model at +0x38; 0x00015D90 allocates the points, [model+0x1C] * 0x5C bytes, at +0x84 and sets the grid +0x10C, +0x110). The
// character's draw draws each chain of [this+0xF5C..+0xF80] (0x00082070..0x00082137 -> 0x00015F90 -> 0x00015BA0), which reads the root
// matrix (+0x44), the points and the grid, and computes the model's matrices ([[+0x38]+0x20]) from them. The update's chain step 0x00015520
// (from 0x0009E910) stores the root (0x00015531..0x00015534, 0x001BA950 into +0x44) and the points (0x000155BF..0x00015614). The draw stores nothing into the chain, so its copy is
// read-only: the chain's bytes with +0x84 aimed at a copy of the points. The model stays live: the draw computes into it, as in serial.
constexpr uint32_t kChainVtable = 0x001C454C;
constexpr uint32_t kChainSize = 0x118;
constexpr uint32_t kChainModel = 0x38;
constexpr uint32_t kChainPoints = 0x84;
constexpr uint32_t kChainPointBytes = 0x5C;
// Spec M19-D18: the model classes: the base (vtable 0x001CAA8C, constructor 0x00048100; operator new(0x74) at 0x00027048 and its other
// creators) and the characters' (vtable 0x001CA5CC, constructor 0x000416C0 over the base's; operator new(0x8C) at 0x0002816F, 0x0002A400,
// 0x00031A7B and 0x00031EE3). A model's +0x20 is one world matrix a bone, 0x40 bytes each, [+0x1C] bones (0x000482C2..0x000482F8
// allocate it); a model without a bone tree of its own (+8 null, flag 4 at +0x24: 0x000480C0 tests it) has none. The walker 0x0005E9B0
// stores bone i's matrix there for whoever calls 0x00047970 with the model (0x0005EA95..0x0005EA9D), and the draws that follow read it
// (0x000480C0, 0x00069D70, 0x00069DC0). The walker's other per-model stores go nowhere under 0x00047970 (its mode 2 handler, the table
// 0x001FA1B0's third row, is 0x00011C90, the empty stub). A model is shared by every object that names it, so the array is scratch that
// each side computes before it reads it: a proxy gives the draw its own. The proxy is the model's bytes, with +0x20 aimed at a copy of the
// matrices taken at the post (the update's, which a draw reads when it draws a model it did not compute in that call).
struct ModelClass {
    uint32_t vtable, size;
};
constexpr ModelClass kModelClasses[] = {{0x001CAA8C, 0x74}, {0x001CA5CC, 0x8C}};
constexpr uint32_t kModelBones = 0x1C;
constexpr uint32_t kModelMatrices = 0x20;
constexpr uint32_t kBoneMatrixBytes = 0x40;
constexpr uint32_t kMaxModelBones = 256;
// The animated task objects (0x000B4150: _malloc(0x21C); 0x000AD7C0 writes, 0x000AD040 reads) and the two character task objects
// (0x000A6980: _malloc(0x1178); the update's 0x00084E80 and its callees write, the draw method 0x00082770 and 0x00081860 read).
constexpr SnapshotClass kSnapshotClasses[] = {
    {0x001CD6E8, 0x21C, 0x000AD4B0, 0x000ACFB0, 0x000AD040},
    // The character's models (+0xF20 to +0xF50, thirteen from the bank: 0x0009CC5F..0x0009CC80) are proxied, spec M19-D18: its draw
    // (0x00081860) computes a model's matrices at 0x00081A55 (0x00047970 on [this + [this+0xF88]*4 + 0xF20]) in every pass it is drawn in
    // (0x4000, 0x40, 0x1000) and then draws under them (pass 0x4000's parts at 0x00082720, through 0x0006A100), while the update computes
    // them for itself. Beside the draw the update's stores landed between the draw's and its reads: Corn's hat on another tick's bones, two
    // poses alternating, the shadow's polygons across the screen (session s132). Its ten hair and hood chains (+0xF5C to +0xF80, stored at
    // 0x0009CD0F) are copied for the draw too (kChainVtable): the update's chain step rewrites their roots and points beside the draw.
    {0x001CCFF8, 0x1178, 0x00084200, 0x0007E830, 0x00082770, 0, 0, 0, false, {0, 0, 0, 0}, 0xF20, 13, 0xF5C, 10},
    // The census's other snapshot words (spec M19-D8 step 3): the characters' two 0x1E9C children (constructed by 0x000963E0 and
    // 0x000969E0 from the character's constructor; draws 0x00096560, 0x00096B60), the 0x4C map-object class that 0x000BA290
    // creates for its case 5 (constructor 0x000B4FD0, destructor 0x000B5CC0, draw 0x000B5EB0) and the 0xD0 stage-sequence
    // class (0x0007B8D0 creates it with 0x0007B850; destructor 0x0007AF80, draw 0x0007B750). Each class's destructor is the
    // function that stores its vtable a second time; vtable + 0xC is the draw (the walk's +0xC call).
    {0x001C4D10, 0xC4, 0x00024670, 0x000243F0, 0x00024400},   // 0x00012AE0's _malloc(0xC4); the census's 0x04E4831C (60 of 212 jobs)
    {0x001CD910, 0x4C, 0x000B4FD0, 0x000B5CC0, 0x000B5EB0, 0x44, 0x48, 0x248},   // 0x000B4FD0: [this+0x44] = _malloc(count * 0x248)
    // The classes whose draw stores into the object (see kMergeClasses' note below): copied, and merged back at the join.
    {0x001CDAE0, 0x1A0, 0x000BD8D0, 0x000BDAE0, 0x000BDFD0, 0, 0, 0, true},
    {0x001CD730, 0x1D4, 0x000ADE90, 0x000AE220, 0x000AE560, 0, 0, 0, true},
    // Dogenzaka's stage window (spec M19-D8, PC census t24300-25300): the 0x4C pool class with 0x54-byte records that 0x00044740 creates
    // (constructor 0x00043C00, destructor 0x000432E0, update 0x000433C0, draw 0x00043EC0; the draw stores into the records too: merged
    // back), 87 contested words, 34 of them changing in up to 17 of 1001 windows; and the character's 0x240-byte child (constructor
    // 0x000A4D80, destructor 0x000A2820, update 0x000A28B0, draw 0x000A2960).
    {0x001CA678, 0x4C, 0x00043C00, 0x000432E0, 0x00043EC0, 0x44, 0x48, 0x54, true},
    // The 0xD0 stage-sequence class (0x0007B8D0 creates it with 0x0007B850; destructor 0x0007AF80, update 0x0007AF90, draw 0x0007B750): two of
    // its words change in 8 and 15 of 212 windows of the title flyover, read by the draw (the PC census with copies on, D11).
    {0x001CCE70, 0xD0, 0x0007B850, 0x0007AF80, 0x0007B750},
    // The character's 0x240-byte child (merged back: its draw stores into it). It was left out of p85 to p89 for the device's deaths of
    // d8-s47 to s51, which were the H class's flag race (spec M19-D10), not this copy.
    {0x001CD518, 0x240, 0x000A4D80, 0x000A2820, 0x000A2960, 0, 0, 0, true},
    // The 0xCC- and 0xD0-byte children of the 0x000C2xxx family (vtable 0x001CDCB0: slot 0 0x000C2630 refreshes the position from [this+0x78],
    // update 0x000C2700, late update 0x000C3800; constructor 0x000C23D0, no destructor that stores the vtable, no draw of their own):
    // their update rewrites fields every tick that pass 0x100 reads through the container's draw (the hub census with copies on: 3 to 5
    // words changing in 485 of 501 windows, read by 0x000C25D0). Nothing stores into them from the draw (no merge).
    {0x001CDCB0, 0xCC, 0x000C23D0, 0, 0, 0, 0, 0, false, {0xC8}},   // (0x000C38E4: _malloc(0xCC); its +0xC8 is the next child: the list is walked through the copies)
    {0x001CDC60, 0xD0, 0x000C2010, 0x000C2030, 0, 0, 0, 0, false, {0xC8}},   // the other child type of the list (0x000C3908: _malloc(0xD0), for types 0x21 and 0x22)
    // The container of those children (0x4C bytes, created by 0x000C0700; constructor 0x000C3860, destructor 0x000C3970, vtable +0xC the
    // draw 0x000C3A60, which walks the list from [this+0x44] and calls each child's virtual +0x30 and +0x38: the reads of pass 0x100):
    // the head pointer is aimed at the first child's copy.
    {0x001CDD60, 0x4C, 0x000C3860, 0x000C3970, 0x000C3A60, 0, 0, 0, false, {0x44}},
    // Spec M19-D17: the W and 0x290 map-object classes (0x000B9E70's 0x20C- and 0x290-byte rows, 0x000BA0F9 and 0x000B9FD4), merged back
    // like H and G. Their update methods now run beside their pass's rendering call, and each late update stores words that call reads
    // (W's +0x4C and +0xCC, the 0x290 class's +0x190 and +0x194; reverse_classes.h). Constructor and destructor are the two functions
    // that store the vtable (0x000AF0D2 and 0x000AF7AD; 0x000AFF1D and 0x000B01AD).
    {0x001CD7B0, 0x20C, 0x000AF090, 0x000AF790, 0x000AFD40, 0, 0, 0, true},
    {0x001CD7F8, 0x290, 0x000AFEE0, 0x000B0190, 0x000B06E0, 0, 0, 0, true},
    // The E class (0x000B9E70's 0x4C-byte row with 0x1E0-byte records, merged back like X's pool): its update methods run beside its pass
    // since M19-D17, and they write the records' transforms and states (the type handlers) that its pass-0x8 call renders from.
    {0x001CD838, 0x4C, 0x000B0A20, 0x000B1130, 0x000B2D20, 0x44, 0x48, 0x1E0, true},
};
// The merge_back classes are map-object classes of 0x000B9E70's switch (the row's malloc size): 0x000BDFD0 writes this+0x98, +0x9C,
// +0x140, +0x10, a state kept for the next frame's update; the vtable's draw is at +0xC, its constructor and destructor are the two
// functions that store the vtable (the census's mixed and reverse signatures).
// Not copied, with the census's evidence (PC, copies off, the 212 job windows of frames 1171-1441, words that differ between a job's post
// and its join): the characters' two 0x1E9C children, vtables 0x001CD320 and 0x001CD3A0 (constructors 0x000963E0 and 0x000969E0,
// destructors 0x000964B0 and 0x00096AB0, draws 0x00096560 and 0x00096B60; 24 KB of the 45 KB a post copied), whose eight contested words
// changed in no window, and the 0xD0 stage-sequence class, vtable 0x001CCE70 (constructor 0x0007B850, destructor 0x0007AF80, draw
// 0x0007B750), whose three changed in none. The Vita's guest memory copies at about 200 MB/s (s41 to s42: 0.22 ms for 49 KB), so a class
// whose contested words never change is not worth its bytes.
// The 0x4C class with 0x1E0-byte records (E; vtable 0x001CD838, constructor 0x000B0A20, destructor 0x000B1130, draw 0x000B2D20; the
// records are [this+0x44], their count [this+0x48]) and the 0x290 class were left live and gated (spec M19-D10, D16): their draws' stored
// words differed between a job's post and its join in 3 of 197 and 1 of 212 windows, and merging E's records back cost 0.24 ms a frame.
// M19-D17 copied both (above), so that their update methods can run beside their passes.
constexpr uint32_t kSnapshotMax = 256;   // objects copied in all (the arena holds this many of the largest class); one beyond is read live

// Wraps every class's constructor and destructor slot (keeping what they held). False, with `error`, when the translation has no slot
// there. The tests pass classes of their own, with fixture slots.
bool install_object_snapshot(std::string& error, const SnapshotClass* classes = kSnapshotClasses,
                             size_t count = sizeof kSnapshotClasses / sizeof kSnapshotClasses[0]);
// On the game thread with the draw idle (the post): copies the live registered objects into the snapshot, forgets the dead.
void object_snapshot_post();
// On the draw thread, for the draw method's call: the copy of `object` taken at the last post, or `object` itself.
uint32_t object_snapshot_copy_of(uint32_t object);
// Whether `draw` is the draw method of a class copied (the walk's call target).
bool object_snapshot_is_draw(uint32_t draw);
// How many classes' draw method slots were wrapped (every one in the game; the boot refuses fewer, since a draw reached through a
// slot with no wrapper would read the live object).
size_t object_snapshot_draw_wrappers();
// On the game thread at the join, the draw idle: for each merge_back class object, a word the draw changed in
// its copy (copy != the copy as made) is stored into the live object when the live word is still the one the copy was made from,
// so the update's own later store wins. Then the copies are forgotten.
void object_snapshot_merge();
// Merges the entries of one class (its vtable) now, once: the update's first method of a class whose draw stores what the update reads
// (the H class, vtable 0x001CDAE0) calls it after the draw's pass for the class is done, so the update reads what the serial order
// has it read. The join leaves the entries done.
void object_snapshot_merge_class(uint32_t vtable);
// Registered objects, copied by the last post, and live ones past kAnimatedMax (read live).
struct ObjectSnapshotCounts {
    uint64_t posts = 0, copied = 0, overflow = 0, registered = 0, bytes = 0;
    uint64_t merged_words = 0, merge_conflicts = 0, culled_unreadable = 0, culled_vtable = 0, merge_dead = 0;   // dead entries dropped at a post, by how it was told   // the merge's stores, and the words both threads stored
    uint64_t copied_by_class[16] = {};   // by index in the class list, summed over the posts
    uint64_t models = 0, models_refused = 0;   // spec M19-D18: model proxies made, and models refused (not a known model, or no room)
    uint64_t chains = 0, chains_refused = 0;   // spec M19-D18: chain copies made, and chain fields left live (not a chain, or no room)
};
ObjectSnapshotCounts object_snapshot_counts();
// Forgets everything and puts the slot back (tests, after clear_overrides).
// Whether the install made its arena (the copies are on).
bool object_snapshot_installed();
// Stops the copies for the rest of the run (an error in them): the wrappers stay, doing nothing, and the arena stays allocated.
void object_snapshot_disable();
void clear_object_snapshot();

}  // namespace native
