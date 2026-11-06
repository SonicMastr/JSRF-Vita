// Spec M26: the Direct3D front on its own core. The rows' classes (D2), and the deferred log against inline calls: the
// same shadow region, reference counts and front state once drained, captured bytes that the game may change after the
// call (D3), the guest writes made at the call (D4) and the sync calls (a destroying drop).
#include <doctest/doctest.h>

#include <xkrnl/adapter.h>
#include <xkrnl/xdk_replacement.h>

#include <atomic>
#include <cstring>
#include <initializer_list>
#include <map>
#include <string>
#include <thread>
#include <vector>

#include "d3d_fixture.h"
#include "device.h"
#include "front_log.h"
#include "shadows.h"
#include "surfaces.h"

using namespace xd3d8;

namespace {

const xkrnl::XdkReplacement& row(const char* name) {
    for (const xkrnl::XdkReplacement& r : replacements())
        if (std::string(r.name) == name) return r;
    FAIL("no row ", name);
    static xkrnl::XdkReplacement none{};
    return none;
}

// Calls a row the way translated code does: its arguments and a return address on a guest stack, then the entry
// installed in the row's slot (`front` with --d3d-front, `native` without). Returns ESP's change (the popped bytes).
uint32_t call(const char* name, std::initializer_list<uint32_t> args, bool front) {
    const xkrnl::XdkReplacement& r = row(name);
    auto* stack = static_cast<uint32_t*>(test_support::GuestBlock::current()->bytes(256, 16));
    uint32_t* top = stack + 64 - 1 - args.size();
    top[0] = 0xDEADBEEF;   // the return address
    size_t i = 1;
    for (uint32_t a : args) top[i++] = a;
    xkrnl::GuestFrame f;
    f.esp = xmem::guest(top);
    (front ? r.front : r.native)(f);
    return f.esp - xmem::guest(top);
}

// Restores inline mode when a test ends, so the next test's CreateDevice starts no log.
struct FrontModeGuard {
    explicit FrontModeGuard(const FrontLogConfig& c) { set_front_log(c); }
    ~FrontModeGuard() { set_front_log(FrontLogConfig{}); }
};

// What the comparison reads once the log is drained.
struct Outcome {
    std::vector<uint8_t> shadows;
    DWORD texture_common = 0;
    D3DMATRIX world{};
    DWORD vertex_shader = 0;
    D3DBaseTexture* stage0 = nullptr;
};

// One sequence of calls, inline (`front` false) or through the front entries with the given mode. The matrix the
// SetTransform call passes is overwritten right after the call, as a game's stack temporary is.
Outcome run_sequence(D3dFixture& f, bool front) {
    create_jsrf_device();
    D3DTexture* texture = nullptr;
    REQUIRE(D3DDevice_CreateTexture(4, 4, 1, 0, 0x06, 0, out(texture)) == kS_OK);   // A8R8G8B8, the game keeps it
    const uint32_t tex = xmem::guest(texture);

    call("D3DDevice_SetTexture", {0, tex}, front);
    D3DMATRIX* matrix = &test_support::GuestBlock::current()->object<D3DMATRIX>();
    for (int i = 0; i < 16; ++i) matrix->m[i / 4][i % 4] = float(i + 1);
    CHECK(call("D3DDevice_SetTransform", {6, xmem::guest(matrix)}, front) == 4 + 8);
    for (int i = 0; i < 16; ++i) matrix->m[i / 4][i % 4] = -1.0f;   // the game's next use of its temporary
    call("D3DDevice_SetVertexShader", {0x142}, front);
    call("D3DDevice_SetRenderState_CullMode", {0x900}, front);
    // A game store into the region, as translated code makes it: the store, then the hook (game/recomp/cpu.h).
    f.set_render_state(0x2A, 0x77);
    if (front) front_shadow_store(0x0019E0E0 + 0x2A * 4, 4);
    call("D3DDevice_SetTexture", {0, 0}, front);
    front_drain();

    Outcome o;
    o.shadows = f.d3d_globals;
    o.texture_common = texture->Common;
    const detail::StateBlock& s = detail::device().state;
    o.world = s.transforms[6];
    o.vertex_shader = s.vertex_shader;
    o.stage0 = s.textures[0];
    return o;
}

}  // namespace

TEST_CASE("M26-D2: every D3D row has a front entry, in the classes the spec names") {
    std::map<xkrnl::FrontClass, int> classes;
    for (const xkrnl::XdkReplacement& r : replacements()) {
        CHECK_MESSAGE(r.front != nullptr, r.name);
        ++classes[r.front_class];
    }
    CHECK(classes[xkrnl::FrontClass::None] == 0);
    CHECK(classes[xkrnl::FrontClass::Sync] == 38);
    CHECK(classes[xkrnl::FrontClass::Game] == 32);
    CHECK(classes[xkrnl::FrontClass::Logged] == 22);
    // The draws and the setters a draw reads are logged; what returns or waits is sync; the shadow-only setters are
    // game rows, except the two multisample modes, which re-run SetRenderTarget.
    for (const char* name : {"D3DDevice_DrawIndexedVertices", "D3DDevice_SetTexture", "D3DDevice_SetTransform",
                             "D3DDevice_SetVertexShaderConstant", "D3DDevice_Clear", "D3DDevice_End"})
        CHECK_MESSAGE(row(name).front_class == xkrnl::FrontClass::Logged, name);
    for (const char* name : {"D3DDevice_Swap", "D3DDevice_CreateTexture", "D3DVertexBuffer_Lock", "D3DResource_Release",
                             "D3DDevice_GetTransform", "D3DDevice_SetRenderTarget",
                             "D3DDevice_SetRenderState_MultiSampleMode", "D3DDevice_DeleteVertexShader",
                             "D3DDevice_BlockUntilVerticalBlank", "d3d__FUN_0018D660"})
        CHECK_MESSAGE(row(name).front_class == xkrnl::FrontClass::Sync, name);
    for (const char* name : {"D3DDevice_SetRenderState_CullMode", "D3DDevice_SetRenderState_ZBias",
                             "D3DDevice_SetTextureState_TexCoordIndex", "D3DDevice_SetRenderState_Simple"})
        CHECK_MESSAGE(row(name).front_class == xkrnl::FrontClass::Game, name);
}

TEST_CASE("M26-D3, D4: a drained deferred log leaves what inline calls leave, with the bytes of each call") {
    Outcome inline_run;
    {
        D3dFixture f;
        inline_run = run_sequence(f, false);
    }
    D3dFixture f;
    FrontLogConfig config;
    config.mode = xd3d8::FrontMode::Deferred;
    config.bytes = 64u << 10;
    config.block = xmem::guest(f.block.bytes(config.bytes, 4096));
    FrontModeGuard mode(config);
    const Outcome deferred = run_sequence(f, true);
    CHECK(deferred.shadows == inline_run.shadows);
    CHECK(deferred.texture_common == inline_run.texture_common);
    CHECK(std::memcmp(&deferred.world, &inline_run.world, sizeof deferred.world) == 0);
    CHECK(deferred.world.m[0][0] == 1.0f);   // the bytes at the call, not the -1s written after it
    CHECK(deferred.vertex_shader == 0x142);
    CHECK(deferred.stage0 == nullptr);
    CHECK(front_log_line().find("d3d front: deferred, calls ") == 0);
}

TEST_CASE("M26-D4: before the drain the front has not moved, while the game's guest writes are made at the call") {
    D3dFixture f;
    FrontLogConfig config;
    config.mode = xd3d8::FrontMode::Deferred;
    config.bytes = 64u << 10;
    config.block = xmem::guest(f.block.bytes(config.bytes, 4096));
    FrontModeGuard mode(config);
    create_jsrf_device();
    D3DTexture* texture = nullptr;
    REQUIRE(D3DDevice_CreateTexture(4, 4, 1, 0, 0x06, 0, out(texture)) == kS_OK);
    const DWORD before = texture->Common;
    f.clear_dirty();
    call("D3DDevice_SetTexture", {0, xmem::guest(texture)}, true);
    // The internal reference and the dirty bits are the game's to see at once; the bound texture is the front's.
    CHECK(texture->Common == before + kCommonInternalRefOne);
    CHECK((f.shadow(0x0019DED8) & 0x4800) == 0x4800);
    CHECK(detail::device().state.textures[0] == nullptr);
    front_drain();
    CHECK(detail::device().state.textures[0] == reinterpret_cast<D3DBaseTexture*>(texture));
    CHECK(texture->Common == before + kCommonInternalRefOne);   // the front's run took no second reference
}

TEST_CASE("M26-D4: a logged row whose reference drop destroys the resource runs whole after a drain") {
    D3dFixture f;
    FrontLogConfig config;
    config.mode = xd3d8::FrontMode::Deferred;
    config.bytes = 64u << 10;
    config.block = xmem::guest(f.block.bytes(config.bytes, 4096));
    FrontModeGuard mode(config);
    create_jsrf_device();
    D3DTexture* texture = nullptr;
    REQUIRE(D3DDevice_CreateTexture(4, 4, 1, 0, 0x06, 0, out(texture)) == kS_OK);
    call("D3DDevice_SetTexture", {0, xmem::guest(texture)}, true);
    call("D3DResource_Release", {xmem::guest(texture)}, true);   // the game's reference goes; D3D's keeps it
    CHECK(detail::drop_destroys(reinterpret_cast<D3DResource*>(texture)));
    call("D3DDevice_SetTexture", {0, 0}, true);
    // Run at once on the game thread, after the log drained: the front's binding is gone without a further drain.
    CHECK(detail::device().state.textures[0] == nullptr);
    const std::string line = front_log_line();   // published at Swap: only the line's shape here
    CHECK(line.find("(row/destroys/game buffer/oversize)") != std::string::npos);
}

namespace {

// A deferred log of 64 KiB in the fixture's guest block, and a device.
FrontLogConfig deferred_log(D3dFixture& f) {
    FrontLogConfig config;
    config.mode = xd3d8::FrontMode::Deferred;
    config.bytes = 64u << 10;
    config.block = xmem::guest(f.block.bytes(config.bytes, 4096));
    return config;
}

detail::FrontCounts published_counts() {
    detail::FrontLog* log = detail::active_front_log();
    REQUIRE(log != nullptr);
    log->publish();
    return log->published();
}

}  // namespace

TEST_CASE("M26: a log that wraps and runs out of room keeps every call, in order") {
    // 2,000 SetTransform records of 104 bytes (header, stack, the 64-byte matrix) in a 64 KiB log: it wraps three times
    // and the game thread waits for room (deferred mode runs the log then). The front's WORLD matrix is the last one's.
    D3dFixture f;
    FrontModeGuard mode(deferred_log(f));
    create_jsrf_device();
    D3DMATRIX* matrix = &test_support::GuestBlock::current()->object<D3DMATRIX>();
    for (int n = 0; n < 2000; ++n) {
        for (int i = 0; i < 16; ++i) matrix->m[i / 4][i % 4] = float(n * 16 + i);
        call("D3DDevice_SetTransform", {6, xmem::guest(matrix)}, true);
    }
    const detail::FrontCounts counts = published_counts();
    CHECK(counts.room_waits > 0);
    front_drain();
    const D3DMATRIX& world = detail::device().state.transforms[6];
    for (int i = 0; i < 16; ++i) CHECK(world.m[i / 4][i % 4] == float(1999 * 16 + i));
}

TEST_CASE("M26: the game's stores between two calls reach the front as one record per run, with their last bytes") {
    // Three adjacent render-state slots stored one after another, then one of them again: the stores only mark the
    // slots, and the next call's record is preceded by one store record holding the run's bytes as they are then.
    D3dFixture f;
    FrontModeGuard mode(deferred_log(f));
    create_jsrf_device();
    const detail::FrontCounts before = published_counts();
    for (uint32_t s = 0x30; s < 0x33; ++s) {
        f.set_render_state(s, 0x100 + s);
        front_shadow_store(0x0019E0E0 + s * 4, 4);
    }
    f.set_render_state(0x31, 0x777);
    front_shadow_store(0x0019E0E0 + 0x31 * 4, 4);
    const detail::FrontCounts marked = published_counts();
    CHECK(marked.stores - before.stores == 0);        // no record yet
    CHECK(marked.game_stores - before.game_stores == 4);
    call("D3DDevice_SetVertexShader", {0x142}, true);
    const detail::FrontCounts after = published_counts();
    CHECK(after.stores - before.stores == 1);          // one record, ahead of the call's
    front_drain();
    const uint8_t* front = detail::g_front_shadows.base();
    auto front_slot = [front](uint32_t s) {
        uint32_t v;
        std::memcpy(&v, front + (0x0019E0E0 + s * 4 - kD3DGlobalsBase), 4);
        return v;
    };
    CHECK(front_slot(0x30) == 0x130u);
    CHECK(front_slot(0x31) == 0x777u);
    CHECK(front_slot(0x32) == 0x132u);
}

// Spec M27-D4 (found in s115): under --draw-thread overlap the game thread hands the front to the draw thread before it
// posts a job and runs the next update meanwhile, whose render-state writer (0x00150970: the fog states 83-86) stores
// into the snapshot. Serial order puts that store after the job's draws and before the next job's, so the game thread's
// stores are held while another thread owns the front and marked when the front comes back: the next call carries them.
// A store from a third thread is still a foreign one.
TEST_CASE("M27-D4: the game thread's stores while another thread owns the front reach it when the front comes back") {
    D3dFixture f;
    FrontModeGuard mode(deferred_log(f));
    create_jsrf_device();
    // The line's counters are the process's, so the test reads them before and after.
    const auto counter = [](const char* name) {
        const std::string line = front_log_line();
        const size_t at = line.find(name);
        REQUIRE(at != std::string::npos);
        return std::stoull(line.substr(at + std::strlen(name)));
    };
    const uint64_t held_before = counter("stores held across a draw job ");
    const uint64_t foreign_before = counter("stores off the game thread ");
    // The draw thread names itself (overlap_draw_started) and stays alive: the front is known by its stack range, which a
    // thread started after it ended could take over.
    FrontOwner draw;
    std::atomic<int> stage{0};
    std::thread draw_thread([&] {
        draw = this_thread_as_front();
        stage = 1;
        while (stage.load() != 2) std::this_thread::yield();
    });
    while (stage.load() != 1) std::this_thread::yield();
    const FrontOwner game = take_front();                           // overlap_front_to_draw: the game thread gives it away
    restore_front(draw);
    const uint32_t fog_start = 0x0019E0E0 + 84 * 4;
    f.set_render_state(84, 0x3F000000);
    front_shadow_store(fog_start, 4);                               // the update's store: held, not foreign
    std::thread([&] { front_shadow_store(0x0019E0E0 + 0x40 * 4, 4); }).join();   // a third thread's: foreign
    CHECK(counter("stores held across a draw job ") == held_before + 1);
    CHECK(counter("stores off the game thread ") == foreign_before + 1);
    stage = 2;
    draw_thread.join();
    restore_front(game);                                            // overlap_front_to_game, after the join
    call("D3DDevice_SetVertexShader", {0x142}, true);
    front_drain();
    uint32_t v;
    std::memcpy(&v, detail::g_front_shadows.base() + (fog_start - kD3DGlobalsBase), 4);
    CHECK(v == 0x3F000000u);
}

TEST_CASE("M26: a store with no call after it reaches the front at a drain") {
    D3dFixture f;
    FrontModeGuard mode(deferred_log(f));
    create_jsrf_device();
    f.set_render_state(0x40, 0x4242);
    front_shadow_store(0x0019E0E0 + 0x40 * 4, 4);
    front_drain();
    uint32_t v;
    std::memcpy(&v, detail::g_front_shadows.base() + (0x0019E0E0 + 0x40 * 4 - kD3DGlobalsBase), 4);
    CHECK(v == 0x4242u);
}

TEST_CASE("M26: decompiled code's calls through the registry's word invokers are logged as the slot's are") {
    // front_direct, the registry's path: SetTransform from dwords with no guest stack. It is logged (the front's matrix
    // moves only at the drain) and its bytes are the call's.
    D3dFixture f;
    FrontModeGuard mode(deferred_log(f));
    create_jsrf_device();
    D3DMATRIX* matrix = &test_support::GuestBlock::current()->object<D3DMATRIX>();
    for (int i = 0; i < 16; ++i) matrix->m[i / 4][i % 4] = float(100 + i);
    const xkrnl::XdkReplacement& r = row("D3DDevice_SetTransform");
    REQUIRE(r.front_direct != nullptr);
    const uint32_t words[2] = {6, xmem::guest(matrix)};
    xkrnl::GuestFrame frame;
    r.front_direct(0, 0, words, frame);
    for (int i = 0; i < 16; ++i) matrix->m[i / 4][i % 4] = -1.0f;
    CHECK(detail::device().state.transforms[6].m[0][0] != 100.0f);
    front_drain();
    CHECK(detail::device().state.transforms[6].m[0][0] == 100.0f);
    CHECK(detail::device().state.transforms[6].m[3][3] == 115.0f);
}

TEST_CASE("M26-D7 PLANTED: a record that keeps a pointer instead of the bytes reads what the game wrote after the call") {
    // The planted log keeps SetTransform's matrix pointer: the drain then reads the -1s the game wrote after the call,
    // where the real log keeps the call's bytes. This is what the deferred identity test catches.
    D3dFixture f;
    FrontModeGuard mode(deferred_log(f));
    create_jsrf_device();
    D3DMATRIX* matrix = &test_support::GuestBlock::current()->object<D3DMATRIX>();
    detail::g_planted_uncaptured = true;
    for (int i = 0; i < 16; ++i) matrix->m[i / 4][i % 4] = float(i + 1);
    call("D3DDevice_SetTransform", {6, xmem::guest(matrix)}, true);
    for (int i = 0; i < 16; ++i) matrix->m[i / 4][i % 4] = -1.0f;
    front_drain();
    detail::g_planted_uncaptured = false;
    CHECK(detail::device().state.transforms[6].m[0][0] == -1.0f);
}

TEST_CASE("M26: the d3d front line gives each sync row's calls and the game thread's time in their drains") {
    // A sync row (CreateTexture) through the slot: one sync call, its drain timed. The line reads "<row> <calls> (<ms>
    // ms)", so a device session shows which rows the game thread waits at.
    D3dFixture f;
    FrontModeGuard mode(deferred_log(f));
    create_jsrf_device();
    uint32_t* slot = &test_support::GuestBlock::current()->object<uint32_t>();
    call("D3DDevice_CreateTexture", {4, 4, 1, 0, 0x06, 0, xmem::guest(slot)}, true);
    REQUIRE(*slot != 0);
    const std::string line = front_log_line();
    const size_t at = line.find("D3DDevice_CreateTexture 1 (");
    REQUIRE_MESSAGE(at != std::string::npos, line);
    CHECK(line.find(" ms)", at) != std::string::npos);
}

namespace {

uint64_t published_drains(detail::FrontLog* log) {
    log->publish();
    return log->published().drains;
}

}  // namespace

TEST_CASE("M26 lock: a buffer locked this frame or the last locks again without a drain, after its draws ran") {
    D3dFixture f;
    FrontModeGuard mode(deferred_log(f));
    create_jsrf_device();
    D3DVertexBuffer* vb = nullptr;
    REQUIRE(D3DDevice_CreateVertexBuffer(256, 0, 0x42, 0, out(vb)) == kS_OK);
    uint32_t* slot = &test_support::GuestBlock::current()->object<uint32_t>();
    detail::FrontLog* log = detail::active_front_log();
    REQUIRE(log != nullptr);
    // The first Lock has no history on the game thread: the sync call, a drain.
    const uint64_t first = published_drains(log);
    CHECK(call("D3DVertexBuffer_Lock", {xmem::guest(vb), 0, 0, xmem::guest(slot), 0}, true) == 4 + 20);
    CHECK(published_drains(log) == first + 1);
    CHECK(*slot == vb->Data);
    // A logged draw from it, then a second Lock in the same frame: no drain, but the draw's record has run (deferred:
    // the game thread ran the log up to it), so the front read the buffer before the game writes it.
    call("D3DDevice_SetStreamSource", {0, xmem::guest(vb), 16}, true);
    call("D3DDevice_DrawVertices", {5, 0, 3}, true);
    const uint64_t logged = log->records_run();
    CHECK(call("D3DVertexBuffer_Lock", {xmem::guest(vb), 16, 0, xmem::guest(slot), 0}, true) == 4 + 20);
    CHECK(published_drains(log) == first + 1);
    CHECK(log->records_run() > logged);
    CHECK(*slot == vb->Data + 16);
    CHECK(log->published().fast_locks == 1);
    // The front records the Lock in order, and finds nothing named in place to freeze or wait for.
    front_drain();
    CHECK(log->fast_lock_faults() == 0);
}

TEST_CASE("M26 lock: a buffer with no Lock in the last two frames, or after a free, locks through the drain") {
    D3dFixture f;
    FrontModeGuard mode(deferred_log(f));
    create_jsrf_device();
    D3DVertexBuffer* vb = nullptr;
    REQUIRE(D3DDevice_CreateVertexBuffer(256, 0, 0x42, 0, out(vb)) == kS_OK);
    uint32_t* slot = &test_support::GuestBlock::current()->object<uint32_t>();
    detail::FrontLog* log = detail::active_front_log();
    REQUIRE(log != nullptr);
    call("D3DVertexBuffer_Lock", {xmem::guest(vb), 0, 0, xmem::guest(slot), 0}, true);
    // Two Swaps: draws in the frame after could name it in place, so the Lock needs the front's plan.
    call("D3DDevice_Swap", {0}, true);
    call("D3DDevice_Swap", {0}, true);
    const uint64_t before = published_drains(log);
    call("D3DVertexBuffer_Lock", {xmem::guest(vb), 0, 0, xmem::guest(slot), 0}, true);
    CHECK(published_drains(log) == before + 1);
    CHECK(log->published().fast_locks == 0);
    // One Swap: within the window again, the fast path; then a resource freed (a texture the game releases), after
    // which the game thread's history no longer holds.
    call("D3DDevice_Swap", {0}, true);
    call("D3DVertexBuffer_Lock", {xmem::guest(vb), 0, 0, xmem::guest(slot), 0}, true);
    log->publish();
    CHECK(log->published().fast_locks == 1);
    D3DTexture* texture = nullptr;
    REQUIRE(D3DDevice_CreateTexture(4, 4, 1, 0, 0x06, 0, out(texture)) == kS_OK);
    D3DVertexBuffer* other = nullptr;
    REQUIRE(D3DDevice_CreateVertexBuffer(64, 0, 0x42, 0, out(other)) == kS_OK);
    call("D3DResource_Release", {xmem::guest(other)}, true);   // the last reference: destroyed, its memory freed
    const uint64_t freed = published_drains(log);
    call("D3DVertexBuffer_Lock", {xmem::guest(vb), 0, 0, xmem::guest(slot), 0}, true);
    CHECK(published_drains(log) > freed);
    CHECK(log->published().fast_locks == 1);
    front_drain();
    CHECK(log->fast_lock_faults() == 0);
}

TEST_CASE("M26: marked stores flush as runs across the mask's words, the range's last chunk included") {
    // Chunks are 8 bytes from 0x0019DEE0 (the snapshot's start), 32 to a mask word: chunks 30-33 cross a word, chunk 40
    // stands alone, and the range's last dword (0x0019E324, chunk 136) ends it. Three runs, three records.
    D3dFixture f;
    FrontModeGuard mode(deferred_log(f));
    create_jsrf_device();
    const uint32_t addresses[] = {0x0019DEE0 + 30 * 8, 0x0019DEE0 + 31 * 8 + 4, 0x0019DEE0 + 33 * 8,
                                  0x0019DEE0 + 40 * 8, 0x0019E324};
    uint32_t value = 0x5100;
    // The game's view of the region (what a translated store writes, then reports to the hook).
    auto store = [](uint32_t a, uint32_t v) {
        std::memcpy(detail::g_shadows.base() + (a - kD3DGlobalsBase), &v, 4);
        front_shadow_store(a, 4);
    };
    for (uint32_t a : addresses) store(a, ++value);
    store(0x0019DEE0 + 32 * 8, 0x5200);   // inside the first run
    const detail::FrontCounts before = published_counts();
    call("D3DDevice_SetVertexShader", {0x142}, true);
    const detail::FrontCounts after = published_counts();
    CHECK(after.stores - before.stores == 3);
    front_drain();
    value = 0x5100;
    for (uint32_t a : addresses) {
        uint32_t v;
        std::memcpy(&v, detail::g_front_shadows.base() + (a - kD3DGlobalsBase), 4);
        CHECK(v == ++value);
    }
    uint32_t v;
    std::memcpy(&v, detail::g_front_shadows.base() + (0x0019DEE0 + 32 * 8 - kD3DGlobalsBase), 4);
    CHECK(v == 0x5200u);
}
