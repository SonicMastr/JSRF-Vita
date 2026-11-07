// Spec M19-D2's amendment (host_native/runtime/draw_overlap.h): --draw-thread overlap over the recompiler's fixture
// translation, whose slots hold host probes standing in for the turn's tail, its Present decision and end, and the
// wrapper's Present. The test's own thread is the game thread; the draw thread is a real guest thread of the kernel.
#include <doctest/doctest.h>
#include <draw_overlap.h>
#include <game/recomp/runtime.h>
#include <guest_calls.h>
#include <object_snapshot.h>
#include <reverse_classes.h>
#include <recomp_generated.h>
#include <xmem/thread_tag.h>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <thread>
#include <cstring>
#include <string>
#include <vector>

#include "matrix/matrix.h"
#include "native_fixture.h"

namespace {

using game::recomp::Cpu;
using game::recomp::load32;
using game::recomp::store32;

// Fixture slots, each with a bare RET in the fixture translation.
constexpr uint32_t kTail = 0x00011000, kDecision = 0x00011100, kEnd = 0x00011300, kPresent = 0x00011400;
constexpr uint32_t kStateCall = 0x00011500;   // stands in for a state-only D3D call, stdcall void(DWORD)

game::recomp::Function slot_of(uint32_t address) {
    size_t count = 0;
    const game::recomp::DispatchEntry* entries = game::recomp::dispatch_entries(&count);
    for (size_t i = 0; i < count; ++i)
        if (entries[i].address == address) return *entries[i].slot;
    return nullptr;
}

void push(Cpu& c, uint32_t v) {
    c.esp -= 4;
    store32(c.esp, v);
}
uint32_t pop(Cpu& c) {
    const uint32_t v = load32(c.esp);
    c.esp += 4;
    return v;
}

// What the probes saw.
struct Seen {
    uint32_t tail_tag = 99, tail_esp = 0, tail_esi = 0, tail_edi = 0;
    uint8_t tail_frame[16] = {};
    int presents = 0;
    uint32_t present_argument = 0;
    int ends_inline = 0;
};
Seen g_seen;
int g_started = 0, g_to_draw = 0, g_to_game = 0;
// Spec M19-D8 checkpoint 1b: a tail that reaches the emitter gate (what the walk does before the first emitter's draw).
bool g_call_gate = false;
bool g_call_pass_done = false;   // the tail reports the pass g_pass_to_report begun (spec M19-D10), after g_hold
uint32_t g_publish = 0;          // the tail publishes these classes' visibility (spec M19-D17) before g_hold
uint32_t g_pass_to_report = 0x200;
std::atomic<int> g_before_gate{0}, g_after_gate{0};
bool g_skip_asked = false;   // what the catch-up policy's hook answers (spec M19-D5)
std::atomic<bool> g_hold{false};   // the tail waits here, before the gate, until it is cleared (a job still in part 1)
uint64_t g_budget_ns = 0;          // OverlapHooks::frame_budget_ns
uint32_t g_scene_draw_address = 0;
uint32_t g_viewport_address = 0;   // non-zero: the tail calls the viewport pass (its flag word at +0x78, spec M19-D8)
uint32_t g_viewport_seen = 99;
uint32_t g_marker_address = 0;   // non-zero: the tick hook's slot the tail calls after a pause (spec M19-D8's handshake)
std::atomic<bool> g_scene_hold{false};
uint32_t g_scene_game = 0;   // non-zero: the tail reaches the scene draw as 0x00013D79 does
constexpr uint32_t kSceneDraw = 0x00011600;

void viewport_probe(Cpu& c) {   // the viewport pass: reads the flag word through ECX, a thiscall with no stack arguments
    g_viewport_seen = load32(c.ecx + 0x78);
    c.esp += 4;
}
void marker_probe(Cpu& c) {   // the tick hook: a bare RET
    c.esp += 4;
}

// The tail: records, PUSH EDI as 0x00013B32 does, then reaches the Present decision through its slot.
void tail_probe(Cpu& c) {
    g_seen.tail_tag = xmem::thread_tag();
    g_seen.tail_esp = c.esp;
    g_seen.tail_esi = c.esi;
    g_seen.tail_edi = c.edi;
    std::memcpy(g_seen.tail_frame, xmem::host<const uint8_t>(c.esp), 16);
    if (g_publish) native::draw_visibility_published(g_publish);
    while (g_hold.load()) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    if (g_call_pass_done) native::draw_pass_start(g_pass_to_report);
    while (g_scene_hold.load()) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    if (g_viewport_address) {
        push(c, 0x00013D7E);
        c.ecx = g_scene_game;
        slot_of(g_viewport_address)(c);
    }
    if (g_marker_address) {
        std::this_thread::sleep_for(std::chrono::milliseconds(30));
        push(c, 0x00013B38);
        slot_of(g_marker_address)(c);
    }
    if (g_scene_game && g_scene_draw_address) {
        push(c, 0x00013D7E);
        c.ecx = g_scene_game;
        slot_of(kSceneDraw)(c);   // the native scene draw pops its own return address
    }
    if (g_call_gate) {
        g_before_gate.store(1);
        native::draw_part2_gate();
        g_after_gate.store(1);
    }
    push(c, c.edi);
    slot_of(kDecision)(c);
}
// The translations of the decision and end, which run off the draw thread (the inline path).
void decision_probe(Cpu& c) {
    c.edi = pop(c);
    slot_of(kEnd)(c);
}
void end_probe(Cpu& c) {
    ++g_seen.ends_inline;
    store32(c.esi + 0x87E0, load32(c.esi + 0x87E0) + 1);
    store32(c.esi + 0x87E4, load32(c.esi + 0x87E4) + 1);
    c.esi = pop(c);
    c.ebp = pop(c);
    c.ebx = pop(c);
    c.esp += 4;
}
// A state-only call: stdcall, one argument, RET 4. Records the thread, the argument and whether a job was open.
struct StateCall {
    uint32_t tag;
    uint32_t value;
};
std::vector<StateCall> g_state_calls;
void state_probe(Cpu& c) {
    g_state_calls.push_back({xmem::thread_tag(), load32(c.esp + 4)});
    c.esp += 8;
}

// The wrapper's Present: stdcall, one argument (the wrapper), RET 4.
void present_probe(Cpu& c) {
    ++g_seen.presents;
    g_seen.present_argument = load32(c.esp + 4);
    c.esp += 8;
}

struct OverlapFixture : NativeFixture {
    test_support::GuestBlock& guest = *test_support::GuestBlock::current();
    uint32_t game = 0, wrapper_pointer = 0, wrapper = 0, tls_size = 0, matrices = 0;

    OverlapFixture() {
        game::recomp::fixtures::register_translation();
        native::thread_cpu();   // the test's thread becomes the kernel's (adopted): the game thread
        game = xmem::guest(guest.bytes(0x8800));
        wrapper_pointer = xmem::guest(guest.bytes(4));
        wrapper = xmem::guest(guest.bytes(0x100));
        tls_size = xmem::guest(guest.bytes(4));
        matrices = xmem::guest(guest.bytes(0x600));
        const uint32_t vtable = xmem::guest(guest.bytes(0x200));
        store32(wrapper_pointer, wrapper);
        store32(wrapper, vtable);
        store32(vtable + 0xB8, kPresent);
        game::matrix::init_thread_stack(matrices, matrices + 0x100, game::matrix::kGameStackDepth);
        REQUIRE(native::override_with_function(kTail, &tail_probe));
        REQUIRE(native::override_with_function(kDecision, &decision_probe));
        REQUIRE(native::override_with_function(kEnd, &end_probe));
        REQUIRE(native::override_with_function(kPresent, &present_probe));
        if (g_marker_address) REQUIRE(native::override_with_function(g_marker_address, &marker_probe));
        if (g_viewport_address) {
            REQUIRE(native::override_with_function(g_viewport_address, &viewport_probe));
            REQUIRE(native::override_with_function(g_viewport_address + 0x100, &marker_probe));
        }
        REQUIRE(native::override_with_function(kStateCall, &state_probe));
        g_state_calls.clear();
        native::OverlapAddresses addresses;
        addresses.tail = kTail;
        addresses.present_decision = kDecision;
        addresses.end = kEnd;
        addresses.wrapper_pointer = wrapper_pointer;
        addresses.tls_size = tls_size;
        addresses.matrix_globals = matrices;
        addresses.tick_marker = g_marker_address;
        addresses.viewport_draw = g_viewport_address;
        addresses.viewport_flag_setter = g_viewport_address ? g_viewport_address + 0x100 : 0;
        addresses.scene_draw = g_scene_draw_address;   // 0: none (the tests of the scene draw name fixture slots)
        if (g_scene_draw_address) {
            const uint32_t scratch = xmem::guest(guest.bytes(0x40));
            addresses.scene_body = 0x00011800;
            addresses.clock_read = 0x00011E00;
            addresses.frame_timing = 0x00011F00;
            addresses.d3d_last_stream = scratch;
            addresses.state_flag_a = scratch + 4;
            addresses.state_flag_b = scratch + 8;
            addresses.d3d_stream_array = scratch + 0x10;
            addresses.frame_timing_object = scratch + 0x30;
        }
        native::OverlapHooks hooks;
        hooks.draw_thread_started = [] { ++g_started; };
        hooks.front_to_draw = [] { ++g_to_draw; };
        hooks.front_to_game = [] { ++g_to_game; };
        hooks.skip_draw_asked = [] { return g_skip_asked; };
        hooks.frame_budget_ns = g_budget_ns;
        g_skip_asked = false;
        g_hold = false;
        g_seen = Seen{};
        g_started = g_to_draw = g_to_game = 0;
        std::string error;
        REQUIRE(native::install_draw_overlap(addresses, hooks, error));
        const native::DeferredCall deferred[] = {{kStateCall, 1}};
        REQUIRE(native::install_deferred_calls(deferred, 1, error));
    }
    ~OverlapFixture() { native::stop_draw_overlap(); }

    // The game thread at 0x00013B24: the turn's frame (saved ESI, EBP, EBX, the return address) at ESP, EBX 0, EBP 1,
    // ESI the game object.
    Cpu& at_tail() {
        Cpu& c = native::thread_cpu();
        push(c, 0x00013F9E);   // the return address into 0x00013F80
        push(c, 0xB0B0B0B0);   // the caller's EBX
        push(c, 0xEEEEEEEE);   // EBP
        push(c, 0x5E5E5E5E);   // ESI
        c.ebx = 0;
        c.ebp = 1;
        c.esi = game;
        c.edi = 0x0D0D0D0D;
        return c;
    }
};

}  // namespace

TEST_CASE("M19-D2: the game thread posts the tail and ends the turn itself; the draw thread runs it with its frame") {
    OverlapFixture f;
    store32(f.game + 0x87E0, 5);
    store32(f.game + 0x87E4, 9);
    Cpu& c = f.at_tail();
    const uint32_t frame = c.esp;
    uint8_t frame_bytes[16];
    std::memcpy(frame_bytes, xmem::host<const uint8_t>(frame), 16);
    slot_of(kTail)(c);
    // The turn's end on the game thread: the counters, the three POPs and the RET.
    CHECK(c.esp == frame + 16);
    CHECK(c.esi == 0x5E5E5E5E);
    CHECK(c.ebp == 0xEEEEEEEE);
    CHECK(c.ebx == 0xB0B0B0B0);
    CHECK(c.edi == 0x0D0D0D0D);
    CHECK(c.ecx == 6);
    CHECK(c.eax == 10);
    CHECK(load32(f.game + 0x87E0) == 6);
    CHECK(load32(f.game + 0x87E4) == 10);
    // The next turn's PRE clears +0x74 and its update may set it: the tail reads the value it was posted with (0).
    store32(f.game + 0x74, 1);
    native::join_draw_job(native::JoinReason::Turn);
    CHECK(g_seen.tail_tag == xmem::kDrawThreadTag);
    CHECK(g_seen.tail_esi == f.game);
    CHECK(g_seen.tail_edi == 0x0D0D0D0D);
    CHECK(std::memcmp(g_seen.tail_frame, frame_bytes, 16) == 0);
    CHECK(g_seen.tail_esp != frame);              // the draw thread's own stack
    CHECK(g_seen.presents == 1);
    CHECK(g_seen.present_argument == f.wrapper);
    CHECK(g_seen.ends_inline == 0);               // the end's override only popped on the draw thread
    CHECK(load32(f.game + 0x87E0) == 6);          // not incremented twice
    CHECK(g_started == 1);
    CHECK(g_to_draw == 1);
    CHECK(g_to_game == 1);
    const native::OverlapCounts counts = native::overlap_counts();
    CHECK(counts.jobs == 1);
    CHECK(counts.inline_tails == 0);
    CHECK(counts.joins[size_t(native::JoinReason::Turn)] == 1);
}

TEST_CASE("M19-D2: a tail posted with +0x74 set presents nothing, whatever the next turn writes there") {
    OverlapFixture f;
    store32(f.game + 0x74, 1);
    Cpu& c = f.at_tail();
    slot_of(kTail)(c);
    store32(f.game + 0x74, 0);   // the next turn's PRE (0x00013B1C)
    native::join_draw_job(native::JoinReason::Turn);
    CHECK(g_seen.tail_tag == xmem::kDrawThreadTag);
    CHECK(g_seen.presents == 0);
}

TEST_CASE("M19-D2: pacing mode 1 runs the tail on the game thread, through the translations of the decision and end") {
    OverlapFixture f;
    store32(f.game + 0x94, 1);
    store32(f.game + 0x87E0, 5);
    Cpu& c = f.at_tail();
    const uint32_t frame = c.esp;
    slot_of(kTail)(c);
    CHECK(g_seen.tail_tag == 0);
    CHECK(g_seen.tail_esp == frame);
    CHECK(g_seen.ends_inline == 1);
    CHECK(c.esp == frame + 16);
    CHECK(c.esi == 0x5E5E5E5E);
    CHECK(load32(f.game + 0x87E0) == 6);
    CHECK(native::overlap_counts().inline_tails == 1);
    CHECK(native::overlap_counts().jobs == 0);
    CHECK(g_started == 0);   // no draw thread was needed
}

TEST_CASE("M19-D2: the draw overlap refuses an entry with no slot") {
    NativeFixture f;
    game::recomp::fixtures::register_translation();
    const native::OverlapAddresses addresses;   // the game's: not in the fixture translation
    std::string error;
    CHECK_FALSE(native::install_draw_overlap(addresses, native::OverlapHooks{}, error));
    CHECK(error == "native draw overlap requires the translation of 0x00013B24 with a slot and a bare RET or none of its "
                   "own");
}

TEST_CASE("M19-D4: a state call on the game thread while a job is open is kept and made at the join, in order") {
    OverlapFixture f;
    Cpu& c = f.at_tail();
    slot_of(kTail)(c);   // a job is open until the join
    for (const uint32_t value : {0x11u, 0x22u}) {
        const uint32_t esp = c.esp;
        push(c, value);
        push(c, 0x0004ABCD);   // the caller's return address
        slot_of(kStateCall)(c);
        CHECK(c.esp == esp);   // popped as RET 4 pops: return address and argument
    }
    CHECK(g_state_calls.empty());
    native::join_draw_job(native::JoinReason::Turn);
    REQUIRE(g_state_calls.size() == 2);
    CHECK(g_state_calls[0].value == 0x11);
    CHECK(g_state_calls[1].value == 0x22);
    CHECK(g_state_calls[0].tag == 0);   // made on the game thread
    CHECK(native::overlap_counts().deferred_calls == 2);
    // With no job open it is made at once.
    push(c, 0x33);
    push(c, 0x0004ABCD);
    slot_of(kStateCall)(c);
    REQUIRE(g_state_calls.size() == 3);
    CHECK(g_state_calls[2].value == 0x33);
    CHECK(native::overlap_counts().deferred_calls == 2);
}

TEST_CASE("M19-D8: the draw thread stops at the emitter gate until the game thread joins, which releases it") {
    OverlapFixture f;
    g_call_gate = true;
    g_before_gate = 0;
    g_after_gate = 0;
    Cpu& c = f.at_tail();
    slot_of(kTail)(c);
    for (int i = 0; i < 400 && g_before_gate.load() == 0; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(5));
    REQUIRE(g_before_gate.load() == 1);
    std::this_thread::sleep_for(std::chrono::milliseconds(60));
    CHECK(g_after_gate.load() == 0);   // parked: the update (the test's thread) has not joined
    native::join_draw_job(native::JoinReason::Turn);
    CHECK(g_after_gate.load() == 1);
    CHECK(g_seen.presents == 1);
    const native::OverlapCounts counts = native::overlap_counts();
    CHECK(counts.part2_gates == 1);
    CHECK(counts.part2_waits == 1);
    CHECK(counts.part2_wait_ns > 0);
    // The next job: the join released it before it got there, so it passes without waiting.
    g_before_gate = 0;
    g_after_gate = 0;
    Cpu& d = f.at_tail();
    slot_of(kTail)(d);
    native::join_draw_job(native::JoinReason::Turn);
    CHECK(g_after_gate.load() == 1);
    CHECK(native::overlap_counts().part2_gates == 2);
    CHECK(native::overlap_counts().part2_waits <= 2);
    g_call_gate = false;
}

TEST_CASE("M19-D10: the reverse gate holds the game thread until the draw has begun a pass after 0x100, or the job") {
    OverlapFixture f;
    // No job open: nothing to wait for.
    native::reverse_gate_wait(0x000BDE30);
    CHECK(native::overlap_counts().reverse_waits == 0);
    // A job whose tail is still before its pass 0x100: the waiter (not the draw thread) blocks until the pass is reported.
    g_hold = true;
    g_call_pass_done = true;
    Cpu& c = f.at_tail();
    slot_of(kTail)(c);
    std::atomic<bool> through{false};
    std::thread waiter([&] {
        native::reverse_gate_wait(0x000BDE30);
        through = true;
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(80));
    CHECK_FALSE(through.load());   // the draw has not begun a pass after 0x100
    g_hold = false;                // the tail goes on and reports it
    waiter.join();
    CHECK(through.load());
    CHECK(native::overlap_counts().reverse_waits == 1);
    CHECK(native::overlap_counts().reverse_timeouts == 0);
    // The wait is the H class's (0x000BDE30 is its late update), and it lasted the 80 ms the tail held.
    const size_t h = native::reverse_class_of(0x000BDE30);
    CHECK(native::overlap_counts().class_waits[h] == 1);
    CHECK(native::overlap_counts().class_wait_ns[h] >= 60000000ull);
    for (size_t i = 0; i < native::kReverseClassCount; ++i)
        if (i != h) CHECK(native::overlap_counts().class_waits[i] == 0);
    native::join_draw_job(native::JoinReason::Turn);
    // The job reported pass 0x200 once, about 80 ms after its start, and ran no shorter than that.
    const size_t p200 = native::draw_pass_index(0x200);
    REQUIRE(p200 < native::kDrawPassCount);
    CHECK(native::overlap_counts().pass_starts[p200] == 1);
    CHECK(native::overlap_counts().pass_start_ns[p200] >= 60000000ull);
    CHECK(native::overlap_counts().pass_starts[native::draw_pass_index(0x100)] == 0);
    CHECK(native::overlap_counts().job_runs == 1);
    CHECK(native::overlap_counts().job_run_ns >= native::overlap_counts().pass_start_ns[p200]);
    // No post has followed the gate yet: the gate-to-post time counts at the next one.
    CHECK(native::overlap_counts().gated_posts == 0);
    // A job that never reports the pass: the job's end releases the waiter.
    g_call_pass_done = false;
    g_hold = true;
    Cpu& d = f.at_tail();
    slot_of(kTail)(d);
    // This post is the first after the waited gate: it counts the time from the gate's release to it.
    CHECK(native::overlap_counts().gated_posts == 1);
    std::atomic<bool> through2{false};
    std::thread waiter2([&] {
        native::reverse_gate_wait(0x000BDE30);
        through2 = true;
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(60));
    CHECK_FALSE(through2.load());
    g_hold = false;
    waiter2.join();
    CHECK(through2.load());
    native::join_draw_job(native::JoinReason::Turn);
    // After the join no job is open: no wait.
    const uint64_t waits = native::overlap_counts().reverse_waits;
    native::reverse_gate_wait(0x000BDE30);
    CHECK(native::overlap_counts().reverse_waits == waits);
    // The second wait was released by the job's end, not by a pass; no post has followed it.
    CHECK(native::overlap_counts().class_waits[h] == 2);
    CHECK(native::overlap_counts().gated_posts == 1);
}

TEST_CASE("M19-D10: the draw's pass order is the walk's, and a mask outside it has no index") {
    CHECK(native::kDrawPassCount == 15);
    CHECK(native::draw_pass_index(0x4) == 0);
    CHECK(native::draw_pass_index(0x100) == 7);
    CHECK(native::draw_pass_index(0x20000) == 14);
    CHECK(native::draw_pass_index(0x2) == native::kDrawPassCount);
    CHECK(native::draw_pass_index(0x300) == native::kDrawPassCount);   // two passes at once is not one pass
}

TEST_CASE("M19-D10: the E class's methods wait only for a pass after 0x8, the H class's for one after 0x100") {
    OverlapFixture f;
    g_hold = true;
    g_scene_hold = true;
    g_call_pass_done = true;
    g_pass_to_report = 0x10;
    Cpu& c = f.at_tail();
    slot_of(kTail)(c);
    std::atomic<bool> e_through{false}, h_through{false};
    std::thread e_waiter([&] {
        native::reverse_gate_wait(0x000B1290);
        e_through = true;
    });
    std::thread h_waiter([&] {
        native::reverse_gate_wait(0x000BDBA0);
        h_through = true;
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(80));
    CHECK_FALSE(e_through.load());
    CHECK_FALSE(h_through.load());
    g_hold = false;   // the tail reports pass 0x10 begun
    e_waiter.join();
    CHECK(e_through.load());
    std::this_thread::sleep_for(std::chrono::milliseconds(40));
    CHECK_FALSE(h_through.load());   // 0x10 is before the H class's draw is over
    g_scene_hold = false;
    native::join_draw_job(native::JoinReason::Turn);   // the job's end releases it
    h_waiter.join();
    CHECK(h_through.load());
    g_call_pass_done = false;
    g_pass_to_report = 0x200;
}

// Spec M19-D12: a join in the middle of a tick (a run list change, a Direct3D entry, a scratch user, a deletion) must not merge the draw's
// stores into live objects: the update is running, and an object's words would change between two of its methods (the H class's flags
// between its update and its late update killed the PC's idle title). The merge waits for the next tick boundary.
TEST_CASE("M19-D12: a join in the middle of a tick leaves the merge to the next boundary") {
    OverlapFixture f;
    std::string error;
    constexpr native::SnapshotClass merged = {0x001CD910, 0x40, 0x00011B00, 0, 0x000B5EB0, 0, 0, 0, true};   // not a reverse class (reverse_classes.h); 0x00011B00 (scale_or_fail) stands for the constructor
    REQUIRE(native::install_object_snapshot(error, &merged, 1));
    const uint32_t object = xmem::guest(f.guest.bytes(0x40));
    store32(object, merged.vtable);
    for (uint32_t i = 1; i < 16; ++i) store32(object + 4 * i, 0x100 + i);
    Cpu& registrar = native::thread_cpu();
    registrar.ecx = object;
    registrar.esp -= 4;
    store32(registrar.esp, 0x00012345);
    slot_of(0x00011B00)(registrar);
    Cpu& c = f.at_tail();
    slot_of(kTail)(c);   // the post: the copy is made
    const uint32_t copy = native::object_snapshot_copy_of(object);
    REQUIRE(copy != object);
    store32(copy + 0x10, 0xAAAA0001);   // the draw's store
    native::join_draw_job(native::JoinReason::RunList);
    CHECK(load32(object + 0x10) == 0x104u);   // the update is running: not merged
    native::join_draw_job(native::JoinReason::Turn);   // the next tick's tail: the boundary
    CHECK(load32(object + 0x10) == 0xAAAA0001u);
    CHECK(native::object_snapshot_counts().merged_words == 1);
    native::clear_object_snapshot();
}

TEST_CASE("M19-D12: the H class's flags are merged at the gate, before its first method of the tick") {
    OverlapFixture f;
    std::string error;
    constexpr native::SnapshotClass h = {0x001CDAE0, 0x40, 0x00011B00, 0, 0x000BDFD0, 0, 0, 0, true};
    REQUIRE(native::install_object_snapshot(error, &h, 1));
    const uint32_t object = xmem::guest(f.guest.bytes(0x40));
    store32(object, h.vtable);
    for (uint32_t i = 1; i < 16; ++i) store32(object + 4 * i, 0x100 + i);
    Cpu& registrar = native::thread_cpu();
    registrar.ecx = object;
    registrar.esp -= 4;
    store32(registrar.esp, 0x00012345);
    slot_of(0x00011B00)(registrar);
    g_call_pass_done = true;   // the fake tail reports a pass after 0x100
    g_pass_to_report = 0x200;
    Cpu& c = f.at_tail();
    slot_of(kTail)(c);
    const uint32_t copy = native::object_snapshot_copy_of(object);
    REQUIRE(copy != object);
    store32(copy + 0x10, 0xAAAA0001);   // the H draw's flag store
    native::reverse_gate_wait(0x000BDBA0);   // the update's first H method: waits for the draw's pass, then merges
    CHECK(load32(object + 0x10) == 0xAAAA0001u);   // before the join
    store32(object + 0x10, 0xBBBB0001);            // the update's own store
    native::join_draw_job(native::JoinReason::Turn);
    CHECK(load32(object + 0x10) == 0xBBBB0001u);   // the join does not merge it again
    CHECK(native::object_snapshot_counts().merged_words == 1);
    g_call_pass_done = false;
    native::clear_object_snapshot();
}

// Spec M19-D13: each copied class whose update reads what its draw writes is merged at its own gate: the update's first method of the tick waits
// until the draw has begun a pass after the class's, then merges the class (once for a job), before the join.
void check_class_merged_at_gate(uint32_t vtable, uint32_t update_method, uint32_t draw_pass) {
    OverlapFixture f;
    std::string error;
    const native::SnapshotClass cls = {vtable, 0x40, 0x00011B00, 0, 0x000AE560, 0, 0, 0, true};   // 0x00011B00 (scale_or_fail) stands for the constructor
    REQUIRE(native::install_object_snapshot(error, &cls, 1));
    const uint32_t object = xmem::guest(f.guest.bytes(0x40));
    store32(object, vtable);
    for (uint32_t i = 1; i < 16; ++i) store32(object + 4 * i, 0x100 + i);
    Cpu& registrar = native::thread_cpu();
    registrar.ecx = object;
    registrar.esp -= 4;
    store32(registrar.esp, 0x00012345);
    slot_of(0x00011B00)(registrar);
    // The fake tail reports the pass that follows the class's, after g_hold: the gate waits for it.
    uint32_t next = 0;
    for (size_t i = 0; i + 1 < sizeof native::kDrawPassOrder / sizeof native::kDrawPassOrder[0]; ++i)
        if (native::kDrawPassOrder[i] == draw_pass) next = native::kDrawPassOrder[i + 1];
    REQUIRE(next != 0);
    g_hold = true;
    g_call_pass_done = true;
    g_pass_to_report = next;
    Cpu& c = f.at_tail();
    slot_of(kTail)(c);
    const uint32_t copy = native::object_snapshot_copy_of(object);
    REQUIRE(copy != object);
    store32(copy + 0x10, 0xAAAA0001);   // the draw's store
    std::atomic<bool> through{false};
    std::thread waiter([&] {
        native::reverse_gate_wait(update_method);
        through = true;
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(80));
    CHECK_FALSE(through.load());                      // the draw has not begun a pass after the class's
    CHECK(load32(object + 0x10) == 0x104u);           // and nothing is merged
    g_hold = false;
    waiter.join();
    CHECK(through.load());
    CHECK(load32(object + 0x10) == 0xAAAA0001u);      // merged at the gate, before the join
    store32(object + 0x10, 0xBBBB0001);               // the update's own store
    native::join_draw_job(native::JoinReason::Turn);
    CHECK(load32(object + 0x10) == 0xBBBB0001u);      // the join does not merge it again
    CHECK(native::object_snapshot_counts().merged_words == 1);
    g_call_pass_done = false;
    g_pass_to_report = 0x200;
    native::clear_object_snapshot();
}

TEST_CASE("M19-D13: the G class's words are merged at its gate, after the draw's pass 0x10") {
    check_class_merged_at_gate(0x001CD730, 0x000AE290, 0x10);
}

TEST_CASE("M19-D13: the X class's words are merged at its gate") {
    check_class_merged_at_gate(0x001CA678, 0x00043370, native::kReverseClasses[2].draw_pass);
}

TEST_CASE("M19-D13: every gated class's draw pass is one of the walk's passes, and no method is in two classes") {
    for (size_t i = 0; i < native::kReverseClassCount; ++i) {
        bool found = false;
        for (uint32_t p : native::kDrawPassOrder) found = found || p == native::kReverseClasses[i].draw_pass;
        CHECK(found);
        CHECK(native::reverse_class_of(native::kReverseClasses[i].update) == i);
        CHECK(native::reverse_class_of(native::kReverseClasses[i].late_update) == i);
    }
}

// Spec M19-D14: a class's methods are gated in their own slots, so every walk that calls them waits: the game updates through two walks and ends
// the tick through five, and a gate in the native walk's call reached one of each (the PC's stage route died in the other).
TEST_CASE("M19-D14: the gate is in the method's slot: a call that no native walk makes waits for the draw's pass too") {
    OverlapFixture f;
    // scale_or_fail (0x00011B00, cdecl int(int a): a * 1000) as the update method and absolute (0x00011F00) as the late update method.
    const native::ReverseClass table[] = {{0, 0x00011B00, 0x00011F00, 0x100}};
    CHECK(native::install_reverse_gates(table, 1) == 2);
    g_hold = true;
    g_scene_hold = true;
    g_call_pass_done = true;
    g_pass_to_report = 0x100;   // the class's own pass: not enough
    Cpu& c = f.at_tail();
    slot_of(kTail)(c);
    std::atomic<bool> through{false};
    std::atomic<uint32_t> result{0};
    const uint32_t stack = xmem::guest(f.guest.bytes(0x100));
    std::thread caller([&] {
        Cpu cpu = native::thread_cpu();
        cpu.esp = stack + 0xF0;
        store32(cpu.esp, 0x00012345);   // the return address
        store32(cpu.esp + 4, 7);        // a
        slot_of(0x00011B00)(cpu);
        result = cpu.eax;
        through = true;
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(80));
    CHECK_FALSE(through.load());   // the draw has not begun a pass after 0x100
    g_hold = false;                // the tail reports 0x100: still not after it
    std::this_thread::sleep_for(std::chrono::milliseconds(40));
    CHECK_FALSE(through.load());
    g_scene_hold = false;
    native::join_draw_job(native::JoinReason::Turn);   // the job's end releases it
    caller.join();
    CHECK(through.load());
    CHECK(result.load() == 7000u);   // and the method itself ran
    g_call_pass_done = false;
    g_pass_to_report = 0x200;
}

TEST_CASE("M19-D13: the Y class has no gate: no update method of it reads what its draw writes") {
    CHECK(native::reverse_class_of(0x000A5070) == native::kReverseClassCount);
    CHECK(native::reverse_class_of(0x000A28B0) == native::kReverseClassCount);
    CHECK(native::reverse_class_of(0x000AE290) != native::kReverseClassCount);   // G
    CHECK(native::reverse_class_of(0x000433C0) != native::kReverseClassCount);   // X
}

// Spec M19-D16: the 0x290 class (vtable 0x001CD7F8, created by 0x000B9E70 with the task flags 0x00200100, so drawn in pass 0x100, and
// drawn live) is W's pattern: its draw (0x000B06E0) stores +0x130, +0x134 and +0x230, its update (0x000B0210) reads +0x130 and stores
// +0x230, its late update (0x000B0600) reads +0x130 and clears +0x130 and +0x134.
TEST_CASE("M19-D16: the 0x290 class is gated after the draw's pass 0x100, copied since M19-D17") {
    const size_t i = native::reverse_class_of(0x000B0210);
    REQUIRE(i != native::kReverseClassCount);
    CHECK(native::reverse_class_of(0x000B0600) == i);
    CHECK(native::kReverseClasses[i].update == 0x000B0210u);
    CHECK(native::kReverseClasses[i].late_update == 0x000B0600u);
    CHECK(native::kReverseClasses[i].draw_pass == 0x100u);
    CHECK(native::kReverseClasses[i].vtable == 0x001CD7F8u);   // copied (object_snapshot.h) since M19-D17: merged at its gate
}

// Spec M19-D17: a class whose visibility calls the draw made early (early_visibility.h) is let through by them before its pass: its update
// at once, its late update too unless the late update rewrites what the pass's rendering call reads live (VisibilityCall::late_waits).
TEST_CASE("M19-D17: the published visibility opens the update's gate before the pass; a late update that must wait still waits") {
    OverlapFixture f;
    // scale_or_fail (0x00011B00) as the update, absolute (0x00011F00) as the late update; the draw slot is only named.
    const native::ReverseClass table[] = {{0, 0x00011B00, 0x00011F00, 0x100, {0x00012200, 7, 0x40, {0x20, 0x24, 0x28, 0x2C, 0x10}, true}}};
    CHECK(native::install_reverse_gates(table, 1) == 2);
    g_hold = true;
    g_scene_hold = true;
    g_publish = 1;
    Cpu& c = f.at_tail();
    slot_of(kTail)(c);
    std::this_thread::sleep_for(std::chrono::milliseconds(40));   // the draw thread publishes, then holds
    native::reverse_gate_wait(0x00011B00);
    CHECK(native::overlap_counts().reverse_waits == 0);
    CHECK(native::overlap_counts().class_early[0] == 1);
    std::atomic<bool> through{false};
    std::thread late([&] {
        native::reverse_gate_wait(0x00011F00);
        through = true;
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(60));
    CHECK_FALSE(through.load());   // the late update waits for a pass after 0x100
    g_hold = false;
    g_scene_hold = false;
    native::join_draw_job(native::JoinReason::Turn);   // the job's end releases it
    late.join();
    CHECK(through.load());
    CHECK(native::overlap_counts().reverse_waits == 1);
    // The next post starts with nothing published: without a publish its update waits for the pass again.
    g_publish = 0;
    g_hold = true;
    g_scene_hold = true;
    Cpu& d = f.at_tail();
    slot_of(kTail)(d);
    std::atomic<bool> again{false};
    std::thread update([&] {
        native::reverse_gate_wait(0x00011B00);
        again = true;
    });
    std::this_thread::sleep_for(std::chrono::milliseconds(60));
    CHECK_FALSE(again.load());
    g_hold = false;
    g_scene_hold = false;
    native::join_draw_job(native::JoinReason::Turn);
    update.join();
    CHECK(again.load());
}

TEST_CASE("M19-D17: without the late update's flag the published visibility lets the late update through too") {
    OverlapFixture f;
    const native::ReverseClass loose[] = {{0, 0x00011B00, 0x00011F00, 0x100, {0x00012200, 7, 0x40, {0x20, 0x24, 0x28, 0x2C, 0x10}, false}}};
    CHECK(native::install_reverse_gates(loose, 1) == 2);
    g_hold = true;
    g_publish = 1;
    Cpu& d = f.at_tail();
    slot_of(kTail)(d);
    std::this_thread::sleep_for(std::chrono::milliseconds(40));
    native::reverse_gate_wait(0x00011F00);
    CHECK(native::overlap_counts().reverse_waits == 0);
    g_hold = false;
    native::join_draw_job(native::JoinReason::Turn);
    g_publish = 0;
}

TEST_CASE("M19-D13: a join before a class's first method of the tick merges the class there") {
    OverlapFixture f;
    std::string error;
    const native::SnapshotClass cls = {0x001CD730, 0x40, 0x00011B00, 0, 0x000AE560, 0, 0, 0, true};
    REQUIRE(native::install_object_snapshot(error, &cls, 1));
    const uint32_t object = xmem::guest(f.guest.bytes(0x40));
    store32(object, cls.vtable);
    for (uint32_t i = 1; i < 16; ++i) store32(object + 4 * i, 0x100 + i);
    Cpu& registrar = native::thread_cpu();
    registrar.ecx = object;
    registrar.esp -= 4;
    store32(registrar.esp, 0x00012345);
    slot_of(0x00011B00)(registrar);
    // No G method ran in this tick: a run-list join (the update is running) may merge the class now.
    Cpu& c = f.at_tail();
    slot_of(kTail)(c);
    store32(native::object_snapshot_copy_of(object) + 0x10, 0xAAAA0001);
    native::join_draw_job(native::JoinReason::RunList);
    CHECK(load32(object + 0x10) == 0xAAAA0001u);
    native::join_draw_job(native::JoinReason::Turn);
    native::clear_object_snapshot();
}

TEST_CASE("M19-D5: a tick catch-up leaves unpresented, with a job open, is not drawn: no join, no post, the turn still ends") {
    OverlapFixture f;
    store32(f.game + 0x87E0, 5);
    store32(f.game + 0x87E4, 9);
    g_hold = true;   // the job is still in part 1 when the next tick ends
    Cpu& c = f.at_tail();
    slot_of(kTail)(c);   // tick 1: nothing open, so it is posted whatever the policy says
    g_skip_asked = true;
    CHECK(native::overlap_counts().jobs == 1);
    const uint32_t before_esp = c.esp;
    push(c, 0x00013F9E);
    push(c, 0xB0B0B0B0);
    push(c, 0xEEEEEEEE);
    push(c, 0x5E5E5E5E);
    c.esi = f.game;
    store32(f.game + 0x74, 1);   // the policy set the skip-Present flag
    slot_of(kTail)(c);   // tick 2: the job is open and the budget allows it
    CHECK(c.esp == before_esp);
    CHECK(c.esi == 0x5E5E5E5E);
    CHECK(c.ebx == 0xB0B0B0B0);
    CHECK(load32(f.game + 0x87E0) == 7);   // incremented for both ticks
    CHECK(load32(f.game + 0x87E4) == 11);
    CHECK(c.ecx == 7);
    CHECK(c.eax == 11);
    native::OverlapCounts counts = native::overlap_counts();
    CHECK(counts.jobs == 1);
    CHECK(counts.skipped_draws == 1);
    CHECK(counts.joins[size_t(native::JoinReason::Turn)] == 0);
    CHECK(g_to_draw == 1);   // the front stayed the draw thread's
    CHECK(g_to_game == 0);
    // A state call of the skipped tick is kept with the open job's and made at the join.
    push(c, 0x44);
    push(c, 0x0004ABCD);
    slot_of(kStateCall)(c);
    CHECK(g_state_calls.empty());
    g_hold = false;
    native::join_draw_job(native::JoinReason::Turn);
    REQUIRE(g_state_calls.size() == 1);
    CHECK(g_seen.presents == 1);   // the posted tick's Present only
}

TEST_CASE("M19-D5: without the policy's ask, or with no job open, or in pacing mode 1, the tail joins and posts as before") {
    OverlapFixture f;
    Cpu& c = f.at_tail();
    g_skip_asked = true;
    slot_of(kTail)(c);   // no job open: posted
    CHECK(native::overlap_counts().jobs == 1);
    CHECK(native::overlap_counts().skipped_draws == 0);
    g_skip_asked = false;
    f.at_tail();
    slot_of(kTail)(c);   // a job open but no ask: joined, then posted
    CHECK(native::overlap_counts().jobs == 2);
    CHECK(native::overlap_counts().skipped_draws == 0);
    CHECK(native::overlap_counts().joins[size_t(native::JoinReason::Turn)] == 1);
    g_skip_asked = true;
    store32(f.game + 0x94, 1);
    f.at_tail();
    slot_of(kTail)(c);   // pacing mode 1: joined, run inline
    CHECK(native::overlap_counts().skipped_draws == 0);
    CHECK(native::overlap_counts().inline_tails == 1);
    CHECK(native::overlap_counts().joins[size_t(native::JoinReason::Turn)] == 2);
}

TEST_CASE("M19-D8: a skipped tick is a tick boundary: a draw parked at its gate is released and joined there, the tick still skipped") {
    OverlapFixture f;
    g_call_gate = true;
    g_before_gate = 0;
    g_after_gate = 0;
    Cpu& c = f.at_tail();
    slot_of(kTail)(c);
    for (int i = 0; i < 400 && g_before_gate.load() == 0; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(5));
    REQUIRE(g_before_gate.load() == 1);
    for (int i = 0; i < 400 && native::overlap_counts().part2_gates == 0; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(5));
    std::this_thread::sleep_for(std::chrono::milliseconds(30));   // parked: the gate state is 1 once it waits
    CHECK(g_after_gate.load() == 0);
    g_skip_asked = true;
    f.at_tail();
    slot_of(kTail)(c);   // the skipped tick's tail
    CHECK(g_after_gate.load() == 1);   // released, and the job ran to its end before the tail returned
    CHECK(g_seen.presents == 1);
    CHECK(g_to_game == 1);
    native::OverlapCounts counts = native::overlap_counts();
    CHECK(counts.skipped_draws == 1);
    CHECK(counts.jobs == 1);
    CHECK(counts.joins[size_t(native::JoinReason::Boundary)] == 1);
    // The job is closed, so the next asked tick posts its own draw.
    f.at_tail();
    slot_of(kTail)(c);
    CHECK(native::overlap_counts().jobs == 2);
    native::join_draw_job(native::JoinReason::Turn);
    g_call_gate = false;
}

TEST_CASE("M19-D8: adaptive ticks: a tick the policy asks to skip that does not fit the frame joins and posts") {
    g_budget_ns = 1;   // nothing fits in 1 ns
    {
        OverlapFixture f;
        g_hold = true;
        Cpu& c = f.at_tail();
        slot_of(kTail)(c);
        g_skip_asked = true;
        g_hold = false;
        f.at_tail();
        slot_of(kTail)(c);
        const native::OverlapCounts counts = native::overlap_counts();
        CHECK(counts.skipped_draws == 0);
        CHECK(counts.not_fitting == 1);
        CHECK(counts.jobs == 2);
        CHECK(counts.joins[size_t(native::JoinReason::Turn)] == 1);
        native::join_draw_job(native::JoinReason::Turn);
    }
    g_budget_ns = 0;
}

TEST_CASE("M19-D8: adaptive ticks: after a job longer than the frame budget, a tick the policy asks to skip joins and posts") {
    g_budget_ns = 10'000'000;   // 10 ms
    {
        OverlapFixture f;
        g_hold = true;
        Cpu& c = f.at_tail();
        slot_of(kTail)(c);   // job 1, which takes 30 ms
        std::this_thread::sleep_for(std::chrono::milliseconds(30));
        g_hold = false;
        native::join_draw_job(native::JoinReason::Turn);
        g_hold = true;
        f.at_tail();
        slot_of(kTail)(c);   // job 2 posted: open
        g_skip_asked = true;
        f.at_tail();
        std::thread release([] {
            std::this_thread::sleep_for(std::chrono::milliseconds(20));
            g_hold = false;
        });
        slot_of(kTail)(c);   // asked, open, a tick would fit the budget, but the last job was too long: it joins job 2, which is released
        release.join();
        const native::OverlapCounts counts = native::overlap_counts();
        CHECK(counts.skipped_draws == 0);
        CHECK(counts.not_fitting == 1);
        CHECK(counts.jobs == 3);
        native::join_draw_job(native::JoinReason::Turn);
    }
    g_budget_ns = 0;
}

// Spec M19-D8: the native scene draw (0x00013930's stand-in) takes the skip flag of the tick it draws, not the live game+0x74.
namespace {
// Spec M19-D8: the native scene draw (0x00013930's stand-in) takes the skip flag of the tick it draws, not the live game+0x74.
constexpr uint32_t kSceneBody = 0x00011800, kClock = 0x00011E00, kTiming = 0x00011F00;
constexpr uint32_t kMethod2 = 0x00012100, kMethod3 = 0x00012200;
int g_scene_bodies = 0, g_method_calls = 0, g_timing_calls = 0, g_clock_calls = 0;
void body_probe(Cpu& c) { ++g_scene_bodies; c.esp += 4; }
void clock_probe(Cpu& c) { ++g_clock_calls; c.esp += 8; }
void timing_probe(Cpu& c) { ++g_timing_calls; c.esp += 4 + 20; }
void method2_probe(Cpu& c) { ++g_method_calls; c.esp += 4 + 8; }
void method3_probe(Cpu& c) { ++g_method_calls; c.esp += 4 + 12; }

}  // namespace

TEST_CASE("M19-D8: the native scene draw takes the skip flag the job was posted with") {
    g_scene_draw_address = kSceneDraw;
    for (const bool flagged : {false, true}) {
        OverlapFixture f;
        REQUIRE(native::override_with_function(kSceneBody, &body_probe));
        REQUIRE(native::override_with_function(kClock, &clock_probe));
        REQUIRE(native::override_with_function(kTiming, &timing_probe));
        REQUIRE(native::override_with_function(kMethod2, &method2_probe));
        REQUIRE(native::override_with_function(kMethod3, &method3_probe));
        const uint32_t vtable = load32(f.wrapper);
        for (const uint32_t offset : {0xA8u, 0x60u, 0x78u, 0x64u, 0x124u, 0x110u, 0x2Cu}) store32(vtable + offset, kMethod2);
        for (const uint32_t offset : {0x144u, 0x14Cu}) store32(vtable + offset, kMethod3);
        g_scene_bodies = g_method_calls = g_timing_calls = g_clock_calls = 0;
        g_scene_game = f.game;
        g_scene_hold = true;
        store32(f.game + 0x74, flagged ? 1 : 0);
        Cpu& c = f.at_tail();
        slot_of(kTail)(c);   // posted with the flag as it is
        store32(f.game + 0x74, flagged ? 0 : 1);   // the next turn's PRE and update: the live flag is no longer the posted one
        g_scene_hold = false;
        native::join_draw_job(native::JoinReason::Turn);
        CHECK(g_scene_bodies == (flagged ? 0 : 1));
        CHECK(g_method_calls == 15);   // 0xA8, 0x60, 0x78, 0x64, four 0x144, 0x124, 0x110, four 0x14C, 0x2C: 15
        CHECK(g_clock_calls == 2);
        CHECK(g_timing_calls == 1);
    }
    g_scene_draw_address = 0;
    g_scene_game = 0;
}

TEST_CASE("M19-D8: after a post the game thread waits for the draw's call of the tick hook, which follows the tail's first reads") {
    g_marker_address = 0x00011C00;
    {
        OverlapFixture f;
        Cpu& c = f.at_tail();
        const auto start = std::chrono::steady_clock::now();
        slot_of(kTail)(c);   // posts; the tail pauses 30 ms before its hook call
        const auto waited = std::chrono::steady_clock::now() - start;
        CHECK(waited >= std::chrono::milliseconds(25));
        CHECK(native::overlap_counts().read_wait_ns >= 25'000'000ull);
        CHECK(native::overlap_counts().read_timeouts == 0);
        native::join_draw_job(native::JoinReason::Turn);
    }
    g_marker_address = 0;
}

TEST_CASE("M19-D8: the viewport pass on the draw thread sees the flag word of the tick it draws, and the word is put back after it") {
    g_viewport_address = 0x00011700;
    {
        OverlapFixture f;
        g_scene_game = f.game;
        g_scene_hold = true;
        store32(f.game + 0x78, 1);   // set by the tick that is drawn
        Cpu& c = f.at_tail();
        slot_of(kTail)(c);   // posted with the flag 1
        store32(f.game + 0x78, 0);   // the next update's start clears it
        g_scene_hold = false;
        native::join_draw_job(native::JoinReason::Turn);
        CHECK(g_viewport_seen == 1);
        CHECK(load32(f.game + 0x78) == 0);   // put back as the update left it
        CHECK(native::overlap_counts().viewport_flag_passes == 1);
    }
    g_viewport_address = 0;
    g_scene_game = 0;
}

TEST_CASE("M19-D15: the state line names an open job, and the same job closed after the join") {
    {
        OverlapFixture f;
        g_scene_game = f.game;
        g_scene_hold = true;   // the draw thread's scene draw waits here: the job stays open
        Cpu& c = f.at_tail();
        slot_of(kTail)(c);
        const std::string open_line = native::overlap_state_line();
        CHECK(open_line.find("open=1") != std::string::npos);
        CHECK(open_line.find("finished=0") != std::string::npos);
        CHECK(open_line.find("jobs=") != std::string::npos);
        CHECK(open_line.find("passes_started=") != std::string::npos);
        CHECK(open_line.find("reverse waits=") != std::string::npos);
        g_scene_hold = false;
        native::join_draw_job(native::JoinReason::Turn);
        const std::string closed_line = native::overlap_state_line();
        CHECK(closed_line.find("open=0") != std::string::npos);
        CHECK(closed_line.find("finished=1") != std::string::npos);
    }
    g_scene_game = 0;
}
