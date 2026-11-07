// Spec M19-D17 (host_native/runtime/early_visibility.h): at the viewport pass's entry the draw thread makes the reverse classes'
// visibility calls that the pass's first walks will make, in their order and with their matrix, and checks each against the pass's own
// call. Over the recompiler's fixture translation, whose slots at 0x00012200 and 0x00012300 hold a host probe standing in for two
// classes' draw methods (thiscall, one argument, RET 4).
#include <doctest/doctest.h>
#include <early_visibility.h>
#include <game/recomp/runtime.h>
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
    if (argument == 2 || argument == 7) {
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
    // The pass's call of a draw slot on `object` with `argument`, as the walk makes it.
    void pass_call(uint32_t draw, uint32_t object, uint32_t argument) {
        Cpu c = native::thread_cpu();
        c.esp = entry.esp - 0x200;
        store32(c.esp, 0x000110FC);
        store32(c.esp + 4, argument);
        c.ecx = object;
        slot_of(draw)(c);
    }
};

using Calls = std::vector<std::pair<uint32_t, uint32_t>>;

}  // namespace

TEST_CASE("M19-D17: the pre-walk makes each class's visibility call for the tasks its pass's first walk draws, in run-list order") {
    EarlyFixture f;
    CHECK(native::early_visibility_prewalk(f.entry) == 3u);   // both classes called
    CHECK(g_calls == Calls{{f.t[0], 2}, {f.t[2], 7}, {f.t[3], 2}, {f.t[5], 7}});
    CHECK(load32(f.t[0] + 0x24) == 7u);
    CHECK(load32(f.t[0] + 0x2C) == 1u);
    CHECK(load32(f.t[1] + 0x24) == 0u);   // outside the view's mask
    CHECK(load32(f.t[4] + 0x24) == 0u);   // not a visibility class
    CHECK(native::early_visibility_counts().calls == 4);
    // The pass's first argument: the flags every drawn task has.
    native::early_visibility_job_end();
    g_calls.clear();
    f.at_entry(0x00800000, 0);
    CHECK(native::early_visibility_prewalk(f.entry) == 2u);
    CHECK(g_calls == Calls{{f.t[5], 7}});
}

TEST_CASE("M19-D17: the pre-walk leaves the thread's registers as it found them, whatever the calls did to them") {
    EarlyFixture f;
    f.entry.edi = 0x0D0D0D0D;
    const uint32_t esp = f.entry.esp;
    g_clobber = true;
    CHECK(native::early_visibility_prewalk(f.entry) == 3u);
    CHECK(f.entry.ecx == f.game);
    CHECK(f.entry.edi == 0x0D0D0D0Du);
    CHECK(f.entry.esp == esp);
    g_clobber = false;
}

TEST_CASE("M19-D17: a mirrored view's second walk runs under the view's translation and skips flag 0x00200000") {
    EarlyFixture f;
    f.at_entry(0, 1);
    CHECK(native::early_visibility_prewalk(f.entry) == 3u);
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
    store32(f.t[0] + 0x24, 0x5555);   // what the pass's call would overwrite if it were made on the object again
    f.pass_call(kDrawA, f.t[0], 2);
    f.pass_call(kDrawA, f.t[3], 2);
    CHECK(native::early_visibility_counts().checked == 2);
    CHECK(native::early_visibility_counts().differed == 0);
    REQUIRE(g_calls.size() == 2);
    CHECK(g_calls[0].first != f.t[0]);   // made on the scratch
    CHECK(load32(f.t[0] + 0x24) == 0x5555u);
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

TEST_CASE("M19-D17: the game's visibility classes are the map objects' four, each call the first walk's argument of its pass") {
    // The table at 0x001EB880: pass 0x10's first walk draws with 2, pass 0x100's with 7.
    size_t with = 0;
    for (const native::ReverseClass& cls : native::kReverseClasses) {
        if (!cls.visibility.draw) continue;
        ++with;
        CHECK(cls.vtable != 0u);   // copied (object_snapshot.h): the pass's rendering call reads the copy
        CHECK(cls.visibility.argument == (cls.draw_pass == 0x10 ? 2u : 7u));
        CHECK(cls.visibility.words[4] == 0x10u);   // the sort depth the walk reads after the call
    }
    CHECK(with == 4);
    CHECK(native::kReverseClasses[native::reverse_class_of(0x000AE430)].visibility.late_waits);    // G's cloth step
    CHECK_FALSE(native::kReverseClasses[native::reverse_class_of(0x000BDE30)].visibility.late_waits);
}
