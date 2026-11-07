// Spec M19-D17 (host_native/runtime/early_visibility.h): at the viewport pass's entry the draw thread makes the reverse classes'
// visibility calls that the pass's first walks will make, in their order and with their matrix, and checks each against the pass's own
// call. Over the recompiler's fixture translation, whose slots at 0x00012200 and 0x00012300 hold a host probe standing in for two
// classes' draw methods (thiscall, one argument, RET 4).
#include <doctest/doctest.h>
#include <early_visibility.h>
#include <game/recomp/runtime.h>
#include <object_snapshot.h>
#include <recomp_generated.h>
#include <xmem/thread_tag.h>

#include <cstdint>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

#include "matrix/matrix.h"
#include "native_fixture.h"

namespace {

using game::recomp::Cpu;
using game::recomp::load32;
using game::recomp::store32;

constexpr uint32_t kDrawA = 0x00012200, kDrawB = 0x00012300, kDrawOther = 0x00012600;   // fixture slots

game::recomp::Function slot_of(uint32_t address) {
    size_t count = 0;
    const game::recomp::DispatchEntry* entries = game::recomp::dispatch_entries(&count);
    for (size_t i = 0; i < count; ++i)
        if (entries[i].address == address) return *entries[i].slot;
    return nullptr;
}

uint32_t float_bits(float f) {
    uint32_t u;
    std::memcpy(&u, &f, 4);
    return u;
}

// The draw probe: argument 2 or 7 stores the five words (+0x20 to +0x2C and +0x10) from the "frustum" value, the current matrix's
// translation and the object's own +0x30; any call records (object, argument).
uint32_t g_frustum = 7;
std::vector<std::pair<uint32_t, uint32_t>> g_calls;
bool g_clobber = false;   // the probe also writes the thread's own registers, as host code under a translation (a typed bridge) does
void probe_draw(Cpu& c) {
    const uint32_t argument = load32(c.esp + 4);
    g_calls.emplace_back(c.ecx, argument);
    if (argument == 1 || argument == 2 || argument == 7) {
        game::Vector3 t{};
        game::matrix::get_translation(&t);
        store32(c.ecx + 0x20, 1);
        store32(c.ecx + 0x24, g_frustum);
        store32(c.ecx + 0x28, float_bits(t.x));
        store32(c.ecx + 0x2C, load32(c.ecx + 0x30) + 1);
        store32(c.ecx + 0x10, 0x3F800000);
    }
    if (g_clobber) {
        native::thread_cpu().edi = 0xDEAD0001;
        native::thread_cpu().ecx = argument;
    }
    c.esp += 8;   // RET 4
}

struct EarlyFixture : NativeFixture {
    test_support::GuestBlock& guest = *test_support::GuestBlock::current();
    uint32_t game = 0, view = 0, va = 0, vb = 0, vc = 0;
    uint32_t t[6] = {};
    native::ReverseClass classes[2] = {};
    Cpu& entry = native::thread_cpu();   // the draw thread's own registers, as the viewport pass's wrapper hands them over

    EarlyFixture() {
        game::recomp::fixtures::register_translation();
        // The matrix stack: the test thread works on a copy of the globals (as the overlap's game thread does), identity at the start.
        const uint32_t globals = xmem::guest(guest.bytes(game::matrix::kStackGlobalsBytes));
        const uint32_t matrices = xmem::guest(guest.bytes(0x600));
        game::matrix::init_thread_stack(globals, matrices, game::matrix::kGameStackDepth);
        game::matrix::g_copy_stack_globals = globals;
        xmem::set_thread_tag(xmem::kMatrixCopyTag);
        // Three classes' vtables: A and B are visibility classes (draw slots 0x00012200, 0x00012300), C is not.
        va = xmem::guest(guest.bytes(0x20));
        vb = xmem::guest(guest.bytes(0x20));
        vc = xmem::guest(guest.bytes(0x20));
        store32(va + 0xC, kDrawA);
        store32(vb + 0xC, kDrawB);
        store32(vc + 0xC, kDrawOther);
        REQUIRE(native::override_with_function(kDrawA, &probe_draw));
        REQUIRE(native::override_with_function(kDrawB, &probe_draw));
        REQUIRE(native::override_with_function(kDrawOther, &probe_draw));
        classes[0] = {va, 0x00012400, 0x00012500, 0x10, {kDrawA, 2, 0x40, {0x20, 0x24, 0x28, 0x2C, 0x10}, true}};
        classes[1] = {vb, 0x00012580, 0x00012680, 0x100, {kDrawB, 7, 0x40, {0x20, 0x24, 0x28, 0x2C, 0x10}, false}};
        std::string error;
        REQUIRE(native::install_early_visibility(classes, 2, error));
        // The game object: its run list and its view (mask 1, mirror translation (5, 0, 0)).
        game = xmem::guest(guest.bytes(0x8800));
        view = xmem::guest(guest.bytes(0x40));
        store32(game + 0x87EC, view);
        store32(view + 0xC, 1);
        store32(view + 0x18, float_bits(5.0f));
        // The run list: t0 A in pass 0x10; t1 A outside the view's mask; t2 B in pass 0x100; t3 A with the mirror's skip flag; t4 C in pass
        // 0x10; t5 B with flag 0x00800000.
        const uint32_t vtables[6] = {va, va, vb, va, vc, vb};
        const uint32_t flags[6] = {0x10, 0x10, 0x100, 0x00200010, 0x10, 0x00800100};
        const uint32_t masks[6] = {1, 2, 1, 1, 1, 1};
        for (int i = 0; i < 6; ++i) {
            t[i] = xmem::guest(guest.bytes(0x40));
            store32(t[i], vtables[i]);
            store32(t[i] + 4, flags[i]);
            store32(t[i] + 0xC, masks[i]);
            store32(t[i] + 0x30, 0x100u * uint32_t(i));
        }
        for (int i = 0; i < 5; ++i) store32(t[i] + 0x34, t[i + 1]);
        store32(game + 0x7FA4, t[0]);
        g_calls.clear();
        g_frustum = 7;
        g_clobber = false;
        // The viewport pass's entry: ECX the game object, [esp] the return address, [esp+4] the required flags, [esp+8] the mirror.
        entry.ecx = game;
        entry.esp = xmem::guest(guest.bytes(0x1000)) + 0xF00;
        at_entry(0, 0);
    }
    ~EarlyFixture() {
        native::clear_early_visibility();
        xmem::set_thread_tag(0);
        game::matrix::g_copy_stack_globals = 0;
    }
    void at_entry(uint32_t required, uint32_t mirrored) {
        store32(entry.esp, 0x00013D7E);
        store32(entry.esp + 4, required);
        store32(entry.esp + 8, mirrored);
    }
    // The pass's call of a draw slot on `object` with `argument`, as the walk makes it: on the thread's own registers, which it leaves with
    // the call's RET 4 made. The entry's registers are put back after.
    void pass_call(uint32_t draw, uint32_t object, uint32_t argument) {
        const Cpu saved = entry;
        Cpu& c = entry;
        c.esp = saved.esp - 0x200;
        store32(c.esp, 0x000110FC);
        store32(c.esp + 4, argument);
        c.ecx = object;
        slot_of(draw)(c);
        CHECK(c.esp == saved.esp - 0x200 + 8);
        entry = saved;
    }
};

using Calls = std::vector<std::pair<uint32_t, uint32_t>>;

}  // namespace

TEST_CASE("M19-D17: the pre-walk makes each class's visibility call for the tasks its pass's first walk draws, in run-list order") {
    EarlyFixture f;
    // Both classes are called, but none of these objects is copied (no object snapshot here): the gates are kept (prewalk returns 0).
    CHECK(native::early_visibility_prewalk(f.entry) == 0u);
    CHECK(g_calls == Calls{{f.t[0], 2}, {f.t[2], 7}, {f.t[3], 2}, {f.t[5], 7}});
    CHECK(load32(f.t[0] + 0x24) == 7u);
    CHECK(load32(f.t[0] + 0x2C) == 1u);
    CHECK(load32(f.t[1] + 0x24) == 0u);   // outside the view's mask
    CHECK(load32(f.t[4] + 0x24) == 0u);   // not a visibility class
    CHECK(native::early_visibility_counts().calls == 4);
    CHECK(native::early_visibility_counts().uncopied == 4);
    // The pass's first argument: the flags every drawn task has.
    native::early_visibility_job_end();
    g_calls.clear();
    f.at_entry(0x00800000, 0);
    CHECK(native::early_visibility_prewalk(f.entry) == 0u);
    CHECK(g_calls == Calls{{f.t[5], 7}});
}

TEST_CASE("M19-D17: the pre-walk leaves the thread's registers as it found them, whatever the calls did to them") {
    EarlyFixture f;
    f.entry.edi = 0x0D0D0D0D;
    const uint32_t esp = f.entry.esp;
    g_clobber = true;
    CHECK(native::early_visibility_prewalk(f.entry) == 0u);
    CHECK(f.entry.ecx == f.game);
    CHECK(f.entry.edi == 0x0D0D0D0Du);
    CHECK(f.entry.esp == esp);
    g_clobber = false;
}

TEST_CASE("M19-D17: a mirrored view's second walk runs under the view's translation and skips flag 0x00200000") {
    EarlyFixture f;
    f.at_entry(0, 1);
    CHECK(native::early_visibility_prewalk(f.entry) == 0u);
    CHECK(g_calls == Calls{{f.t[0], 2}, {f.t[2], 7}, {f.t[3], 2}, {f.t[5], 7}, {f.t[0], 2}, {f.t[2], 7}, {f.t[5], 7}});
    CHECK(load32(f.t[0] + 0x28) == float_bits(5.0f));   // the second walk's call stored last
    CHECK(load32(f.t[3] + 0x28) == float_bits(0.0f));   // skipped by the second walk
    game::Vector3 top{};
    game::matrix::get_translation(&top);
    CHECK(top.x == 0.0f);   // the matrix stack is back where it was
}

TEST_CASE("M19-D17: the pass's own call is checked on a scratch copy, the object left as the pre-walk stored it") {
    EarlyFixture f;
    native::early_visibility_prewalk(f.entry);
    g_calls.clear();
    f.pass_call(kDrawA, f.t[0], 2);
    f.pass_call(kDrawA, f.t[3], 2);
    CHECK(native::early_visibility_counts().checked == 2);
    CHECK(native::early_visibility_counts().differed == 0);
    REQUIRE(g_calls.size() == 2);
    CHECK(g_calls[0].first != f.t[0]);   // made on the scratch, not on the object
    CHECK(g_calls[1].first != f.t[3]);
    // Another argument (the rendering call) is made on the object.
    f.pass_call(kDrawA, f.t[0], 3);
    CHECK(g_calls.back() == std::make_pair(f.t[0], 3u));
    // The pre-walk's arguments are recorded by class.
    CHECK(native::early_visibility_counts().arguments[0] == ((1u << 2) | (1u << 3)));
}

TEST_CASE("M19-D17: a state that changed between the pre-walk and the pass is counted, and the object takes the pass's words") {
    EarlyFixture f;
    native::early_visibility_prewalk(f.entry);
    g_frustum = 9;
    f.pass_call(kDrawB, f.t[2], 7);
    CHECK(native::early_visibility_counts().checked == 1);
    CHECK(native::early_visibility_counts().differed == 1);
    CHECK(load32(f.t[2] + 0x24) == 9u);
}

TEST_CASE("M19-D17: a pass call out of the pre-walk's order, or past its calls, is made as it comes and counted") {
    EarlyFixture f;
    native::early_visibility_prewalk(f.entry);
    g_calls.clear();
    f.pass_call(kDrawA, f.t[3], 2);   // t0 was first
    CHECK(native::early_visibility_counts().out_of_order == 1);
    CHECK(g_calls == Calls{{f.t[3], 2}});
    f.pass_call(kDrawA, f.t[0], 2);
    f.pass_call(kDrawA, f.t[3], 2);
    f.pass_call(kDrawA, f.t[0], 2);   // none left
    CHECK(native::early_visibility_counts().checked == 2);
    CHECK(native::early_visibility_counts().unmatched == 1);
    // A class no pre-walk of the job called is not checked at all.
    native::early_visibility_job_end();
    g_calls.clear();
    f.pass_call(kDrawA, f.t[0], 2);
    CHECK(g_calls == Calls{{f.t[0], 2}});
    CHECK(native::early_visibility_counts().unmatched == 1);
}

TEST_CASE("M19-D17: the pre-walk's calls that the pass never made are counted at the next view and at the job's end") {
    EarlyFixture f;
    native::early_visibility_prewalk(f.entry);
    f.pass_call(kDrawA, f.t[0], 2);
    native::early_visibility_prewalk(f.entry);   // the next view: three of the first view's four were never made
    CHECK(native::early_visibility_counts().not_reached == 3);
    native::early_visibility_job_end();
    CHECK(native::early_visibility_counts().not_reached == 7);
}

TEST_CASE("M19-D17: a later view of the job whose calls store other words than the first's is counted") {
    EarlyFixture f;
    native::early_visibility_prewalk(f.entry);
    native::early_visibility_prewalk(f.entry);   // the same state: the same words
    CHECK(native::early_visibility_counts().later_views == 0);
    g_frustum = 8;
    native::early_visibility_prewalk(f.entry);
    CHECK(native::early_visibility_counts().later_views == 4);
    native::early_visibility_job_end();
    g_frustum = 6;
    native::early_visibility_prewalk(f.entry);   // a new job's first view
    CHECK(native::early_visibility_counts().later_views == 4);
}

TEST_CASE("M19-D17: no pre-walk when another walk draws (a walk mode is set) or the run list is empty") {
    EarlyFixture f;
    store32(f.game + 0x48, 1);
    CHECK(native::early_visibility_prewalk(f.entry) == 0u);
    store32(f.game + 0x48, 0);
    store32(f.game + 0x7FA4, 0);
    CHECK(native::early_visibility_prewalk(f.entry) == 0u);
    CHECK(g_calls.empty());
    CHECK(native::early_visibility_counts().prewalks == 0);
}

TEST_CASE("M19-D17: the game's visibility classes are the map objects' four and E, each call the first walk's argument of its pass") {
    // The table at 0x001EB880: pass 0x10's first walk draws with 2, pass 0x100's with 7.
    size_t with = 0;
    for (const native::ReverseClass& cls : native::kReverseClasses) {
        if (!cls.visibility.draw) continue;
        ++with;
        CHECK(cls.vtable != 0u);   // copied (object_snapshot.h): the pass's rendering call reads the copy
        if (cls.visibility.records) {
            CHECK(cls.draw_pass == 0x8u);   // E: its one call, argument 1 of pass 0x8 (one walk)
            CHECK(cls.visibility.argument == 1u);
            continue;
        }
        CHECK(cls.visibility.argument == (cls.draw_pass == 0x10 ? 2u : 7u));
        CHECK(cls.visibility.words[4] == 0x10u);   // the sort depth the walk reads after the call
    }
    CHECK(with == 5);
    CHECK(native::kReverseClasses[native::reverse_class_of(0x000AE430)].visibility.late_waits);    // G's cloth step
    CHECK_FALSE(native::kReverseClasses[native::reverse_class_of(0x000BDE30)].visibility.late_waits);
}

// The E class's kind (VisibilityCall::records): the pre-walk computes each record's four words natively, and the pass's own call (which
// renders) is made as it comes, checked before and after.
namespace {
uint32_t g_view_class = 1;
uint32_t fake_classify(uint32_t viewed, float* depth) {
    *depth = float(viewed & 0xFF);   // the viewed object's address stands in for its depth
    native::thread_cpu().ecx = 0xDEAD0002;   // as 0x000B9B50's guest call of the device leaves the thread's registers
    return g_view_class;
}
int g_records_draws = 0;
uint32_t g_region_bits = 0;   // the fixture's region bit array
void records_draw(Cpu& c) {   // the E draw's argument-1 path as the game makes it: +0x74, and for state != 10 +0x138, +0x13C and +0x78
    ++g_records_draws;
    const uint32_t object = c.ecx;   // (kept, as the translation keeps it in ESI: the classifier's guest call changes the registers)
    const uint32_t base = load32(object + 0x44);
    for (uint32_t i = 0; i < load32(object + 0x48); ++i) {
        const uint32_t r = base + i * 0x1E0;
        if (!load32(r)) continue;
        const uint32_t region = load32(r + 0x6C);
        if (!((load32(g_region_bits + 4 * (region >> 5)) >> (region & 31)) & 1u)) continue;
        store32(r + 0x74, 1);
        if (load32(r + 0x144) == 10) continue;
        float depth;
        const uint32_t view_class = fake_classify(load32(r + 0x8C), &depth);
        store32(r + 0x138, view_class);
        store32(r + 0x13C, float_bits(depth));
        if (view_class <= 1) store32(r + 0x78, 1);
    }
    c.esp += 8;
}
}  // namespace

TEST_CASE("M19-D17: a records class's words are computed per record at the pre-walk and checked around the pass's own call") {
    NativeFixture fixture;
    game::recomp::fixtures::register_translation();
    test_support::GuestBlock& guest = *test_support::GuestBlock::current();
    Cpu& entry = native::thread_cpu();
    const uint32_t globals = xmem::guest(guest.bytes(game::matrix::kStackGlobalsBytes));
    game::matrix::init_thread_stack(globals, xmem::guest(guest.bytes(0x600)), game::matrix::kGameStackDepth);
    game::matrix::g_copy_stack_globals = globals;
    xmem::set_thread_tag(xmem::kMatrixCopyTag);
    REQUIRE(native::override_with_function(0x00012380, &records_draw));
    const uint32_t vtable = xmem::guest(guest.bytes(0x20));
    store32(vtable + 0xC, 0x00012380);
    const native::ReverseClass table[] = {
        {vtable, 0x00012400, 0x00012500, 0x8, {0x00012380, 1, 0x4C, {0x74, 0x78, 0x138, 0x13C, 0}, false, true}}};
    native::EarlyVisibilityLayout layout;
    layout.region_bits = xmem::guest(guest.bytes(0x20));
    layout.classify_view_depth = &fake_classify;
    store32(layout.region_bits, 0x5);   // regions 0 and 2 seen
    g_region_bits = layout.region_bits;
    std::string error;
    REQUIRE(native::install_early_visibility(table, 1, error, layout));
    // The object: three records (in use in region 0; in use in region 1, unseen; in use in region 2 with state 10), and a task in pass 0x8.
    const uint32_t object = xmem::guest(guest.bytes(0x50));
    const uint32_t records = xmem::guest(guest.bytes(3 * 0x1E0));
    store32(object, vtable);
    store32(object + 4, 0x00200008);
    store32(object + 0xC, 1);
    store32(object + 0x44, records);
    store32(object + 0x48, 3);
    const uint32_t regions[3] = {0, 1, 2}, states[3] = {0, 0, 10};
    for (uint32_t i = 0; i < 3; ++i) {
        const uint32_t r = records + i * 0x1E0;
        store32(r, 1);
        store32(r + 0x6C, regions[i]);
        store32(r + 0x144, states[i]);
        store32(r + 0x8C, 0x40 + i);   // the fake depth (the rotation at +0xB4 stays zero)
        store32(r + 0xC0, float_bits(1.0f));
        store32(r + 0xC4, float_bits(1.0f));
        store32(r + 0xC8, float_bits(1.0f));
    }
    const uint32_t game = xmem::guest(guest.bytes(0x8800)), view = xmem::guest(guest.bytes(0x40));
    store32(game + 0x87EC, view);
    store32(view + 0xC, 1);
    store32(game + 0x7FA4, object);
    entry.ecx = game;
    entry.esp = xmem::guest(guest.bytes(0x1000)) + 0xF00;
    store32(entry.esp + 4, 0);
    store32(entry.esp + 8, 1);   // a mirrored view: one walk, no moved draw, and the second skips flag 0x00200000
    CHECK(native::early_visibility_prewalk(entry) == 0u);   // the records are not copied here: the gate is kept
    CHECK(native::early_visibility_counts().uncopied == 1);
    CHECK(g_records_draws == 0);   // the draw itself is not called: it renders
    CHECK(load32(records + 0x74) == 1u);
    CHECK(load32(records + 0x78) == 1u);
    CHECK(load32(records + 0x13C) == float_bits(64.0f));
    CHECK(load32(records + 0x1E0 + 0x74) == 0u);       // region 1 unseen
    CHECK(load32(records + 0x3C0 + 0x74) == 1u);       // seen, but state 10: nothing more
    CHECK(load32(records + 0x3C0 + 0x138) == 0u);
    // The pass's call, on the thread's own registers as the walk makes it: made, and checked before and after.
    const uint32_t entry_esp = entry.esp;
    Cpu& c = entry;
    c.esp -= 0x100;
    store32(c.esp, 0x000111FC);
    store32(c.esp + 4, 1);
    c.ecx = object;
    slot_of(0x00012380)(c);
    CHECK(g_records_draws == 1);
    CHECK(native::early_visibility_counts().checked == 1);
    CHECK(native::early_visibility_counts().differed == 0);
    // A view class that changed between the two: counted.
    CHECK(c.esp == entry_esp - 0x100 + 8);   // the call's RET 4
    native::early_visibility_job_end();
    entry.esp = entry_esp;
    entry.ecx = game;
    native::early_visibility_prewalk(entry);
    g_view_class = 2;
    c.esp = entry_esp - 0x100;
    store32(c.esp, 0x000111FC);
    store32(c.esp + 4, 1);
    c.ecx = object;
    slot_of(0x00012380)(c);
    CHECK(native::early_visibility_counts().differed == 1);
    g_view_class = 1;
    native::clear_early_visibility();
    xmem::set_thread_tag(0);
    game::matrix::g_copy_stack_globals = 0;
}

TEST_CASE("M19-D17: a skipped viewport pass closes the last pre-walk's calls: its pass calls are made as they come") {
    EarlyFixture f;
    native::early_visibility_prewalk(f.entry);
    store32(f.game + 0x48, 1);   // another walk mode for the next viewport pass
    CHECK(native::early_visibility_prewalk(f.entry) == 0u);
    CHECK(native::early_visibility_counts().skipped == 1);
    CHECK(native::early_visibility_counts().not_reached == 4);
    g_calls.clear();
    f.pass_call(kDrawA, f.t[0], 2);
    CHECK(g_calls == Calls{{f.t[0], 2}});   // on the object itself, not checked against the closed calls
    CHECK(native::early_visibility_counts().checked == 0);
}

TEST_CASE("M19-D17: in a pass of one walk a task with the moved flag is called twice, first under translate_by(+0x18)") {
    EarlyFixture f;
    // Class A in pass 0x8 (one walk; argument 1), a task with flag 0x00080000, a view without the mirror (0x000125E0's moved flags).
    native::clear_early_visibility();
    REQUIRE(native::override_with_function(kDrawA, &probe_draw));   // the slot back to the draw, from the fixture's wrapper
    f.classes[0] = {f.va, 0x00012400, 0x00012500, 0x8, {kDrawA, 1, 0x40, {0x20, 0x24, 0x28, 0x2C, 0x10}, false}};
    std::string error;
    REQUIRE(native::install_early_visibility(f.classes, 1, error));
    store32(f.t[0] + 4, 0x00080008);
    store32(f.t[0] + 0x18, float_bits(3.0f));
    store32(f.game + 0x7FA4, f.t[0]);
    store32(f.t[0] + 0x34, 0);
    native::early_visibility_prewalk(f.entry);
    CHECK(g_calls == Calls{{f.t[0], 1}, {f.t[0], 1}});
    CHECK(load32(f.t[0] + 0x28) == float_bits(0.0f));   // the second, unmoved call stored last
    // The moved call came first: the pass's calls are checked in that order, the first under the walk's translation, the second without.
    game::matrix::push();
    game::matrix::translate_by(xmem::host<const game::matrix::Vector3>(f.t[0] + 0x18));
    f.pass_call(kDrawA, f.t[0], 1);
    game::matrix::pop();
    f.pass_call(kDrawA, f.t[0], 1);
    CHECK(native::early_visibility_counts().checked == 2);
    CHECK(native::early_visibility_counts().differed == 0);
}

// With the object snapshot's copies (object_snapshot.h): the draw is handed the copy, the gate opens (the pre-walk returns the class), the
// live task keeps its words until the gate's merge, and the sort depth the walk reads reaches the live task at the pass's call.
TEST_CASE("M19-D17: with copies the pre-walk publishes the class, and a pass call puts the copy's sort depth into the live task") {
    EarlyFixture f;
    native::clear_early_visibility();
    REQUIRE(native::override_with_function(kDrawA, &probe_draw));   // the slot back to the draw, from the fixture's wrapper
    constexpr uint32_t kConstructor = 0x00011B00;   // a fixture slot standing for the constructor
    const native::SnapshotClass copied[] = {{f.va, 0x40, kConstructor, 0, kDrawA, 0, 0, 0, true}};
    std::string error;
    REQUIRE(native::install_object_snapshot(error, copied, 1));
    REQUIRE(native::install_early_visibility(f.classes, 1, error));   // class A only, over the snapshot's wrapper
    for (uint32_t task : {f.t[0], f.t[3]}) {
        Cpu c = native::thread_cpu();
        c.esp = f.entry.esp - 0x300;
        store32(c.esp, 0x00012345);
        c.ecx = task;
        slot_of(kConstructor)(c);
    }
    native::object_snapshot_post();
    const uint32_t copy0 = native::object_snapshot_copy_of(f.t[0]);
    REQUIRE(copy0 != f.t[0]);
    CHECK(native::early_visibility_prewalk(f.entry) == 1u);   // every object called is copied: the gate opens
    CHECK(native::early_visibility_counts().uncopied == 0);
    // (Off the draw thread the snapshot's wrapper does not hand the draw the copy, and this test cannot run as the draw thread: its matrix
    // stack would be the game's globals. So the probe's stores went to the live tasks, and the check finds the copy's words differ.)
    f.pass_call(kDrawA, f.t[0], 2);
    CHECK(load32(copy0 + 0x10) == 0x3F800000u);         // the pass's words, into the copy
    CHECK(load32(f.t[0] + 0x10) == load32(copy0 + 0x10));   // and the sort depth into the live task, where 0x000110FC reads it
    native::clear_object_snapshot();
}
