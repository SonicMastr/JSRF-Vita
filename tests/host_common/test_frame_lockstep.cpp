// The frame hook (spec M4b-D8, D11; plan ruling R8) over a fake guest: hash log, comparison, poke and dump.
#include <doctest/doctest.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

#include "lockstep/frame_lockstep.h"

using namespace host::lockstep;

namespace {

struct FakeGuest {
    std::vector<uint8_t> globals = std::vector<uint8_t>(kGameGlobalsEnd - kGameGlobalsBegin);
    std::vector<std::string> lines;
    unsigned stopped_with = 0;
    std::string stop_line;
    uint8_t* at(uint32_t address) { return &globals[address - kGameGlobalsBegin]; }
    // The game moves on between frames: a counter at an address no test pokes, so every frame hashes differently
    // (a comparer that looked up frame n-1 or n+1 of the reference would report a divergence).
    void advance_to(uint64_t frame) {
        const uint32_t value = uint32_t(frame * 100);
        std::memcpy(at(0x0022E590), &value, 4);
    }
    LockstepEnv env() {
        LockstepEnv e;
        e.bytes = [this](uint32_t address, uint32_t size) -> const uint8_t* {
            return address >= kGameGlobalsBegin && address + size <= kGameGlobalsEnd ? at(address) : nullptr;
        };
        e.writable_dword = [this](uint32_t address) { return reinterpret_cast<uint32_t*>(at(address)); };
        e.heap_runs = [] { return std::vector<xkrnl::MemoryRun>{}; };
        e.log = [this](const std::string& line) { lines.push_back(line); };
        e.stop = [this](unsigned code, const std::string& line) {
            stopped_with = code;
            stop_line = line;
        };
        return e;
    }
};

std::string read_text(const std::filesystem::path& p) {
    std::ifstream in(p, std::ios::binary);
    std::stringstream s;
    s << in.rdbuf();
    return s.str();
}

LockstepHeader header() {
    LockstepHeader h;
    h.xbe_sha1 = std::string(40, 'a');
    h.arena_base = 0x10000000;
    h.deterministic = true;
    h.zcache_warm = true;
    h.host_sha1 = std::string(40, 'b');
    return h;
}

}  // namespace

TEST_CASE("a run compared with its own hash log agrees, and a poke is caught at its frame, region and tick") {
    const std::filesystem::path dir = std::filesystem::temp_directory_path() / "jsrf_test_frame_lockstep";
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir / "dump");
    std::string err;

    // The reference run: three frames.
    FakeGuest a;
    LockstepOptions write_options;
    write_options.hash_log = dir / "reference.txt";
    std::unique_ptr<FrameLockstep> writer = FrameLockstep::create(write_options, header(), a.env(), err);
    REQUIRE_MESSAGE(writer, err);
    for (uint64_t n = 1; n <= 3; ++n) {
        a.advance_to(n);
        writer->on_frame(n);
    }
    writer.reset();
    const std::string reference = read_text(dir / "reference.txt");
    CHECK(reference.rfind("# jsrf-lockstep 3\n# xbe-sha1 ", 0) == 0);
    CHECK(reference.find("\nframe 3 tick 0 game_globals=") != std::string::npos);
    {
        // Three frames, three different game_globals hashes.
        std::string err_log;
        const std::optional<HashLog> log = parse_hash_log(reference, err_log);
        REQUIRE_MESSAGE(log, err_log);
        REQUIRE(log->frames.size() == 3);
        CHECK(log->frames[0].hashes[0].hash != log->frames[1].hashes[0].hash);
        CHECK(log->frames[1].hashes[0].hash != log->frames[2].hashes[0].hash);
        CHECK(log->frames[0].hashes[0].hash != log->frames[2].hashes[0].hash);
    }

    // The same memory agrees with it.
    FakeGuest b;
    LockstepOptions compare_options;
    compare_options.hash_compare = dir / "reference.txt";
    std::unique_ptr<FrameLockstep> same = FrameLockstep::create(compare_options, header(), b.env(), err);
    REQUIRE_MESSAGE(same, err);
    for (uint64_t n = 1; n <= 3; ++n) {
        b.advance_to(n);
        same->on_frame(n);
    }
    CHECK(b.stopped_with == 0);

    // A poke at frame 2, dumped there too: the run stops at frame 2 in game_globals, after writing the dump.
    FakeGuest c;
    LockstepOptions poke_options = compare_options;
    poke_options.pokes = {Poke{0x0022E58C, 0x12345678, 2}};
    poke_options.dump_frame = 2;
    poke_options.dump_dir = dir / "dump";
    std::unique_ptr<FrameLockstep> poked = FrameLockstep::create(poke_options, header(), c.env(), err);
    REQUIRE_MESSAGE(poked, err);
    c.advance_to(1);
    poked->on_frame(1);
    CHECK(c.stopped_with == 0);
    c.advance_to(2);
    poked->on_frame(2);
    CHECK(c.stopped_with == 3);
    CHECK(c.stop_line == "lockstep: diverged at frame 2 (tick 0) in game_globals");
    CHECK(std::find(c.lines.begin(), c.lines.end(), "lockstep: poked 0x0022E58C = 0x12345678 at frame 2") != c.lines.end());
    // The dump holds the poked dword at its offset in game_globals.bin, and map.txt names the run.
    const std::string globals = read_text(dir / "dump" / "game_globals.bin");
    REQUIRE(globals.size() == kGameGlobalsEnd - kGameGlobalsBegin);
    uint32_t poked_value = 0;
    std::memcpy(&poked_value, globals.data() + (0x0022E58C - kGameGlobalsBegin), 4);
    CHECK(poked_value == 0x12345678);
    const std::string map = read_text(dir / "dump" / "map.txt");
    // Built from the constants (pre-flight P4), so Task 8's widening of kGameGlobalsEnd does not break it.
    char globals_line[96];
    std::snprintf(globals_line, sizeof globals_line, "game_globals 0x00000000 0x%08X 0x%08X\n", kGameGlobalsBegin,
                  kGameGlobalsEnd - kGameGlobalsBegin);
    CHECK(map == std::string("# jsrf-lockstep-dump 1\n# frame 2 tick 0\n") + globals_line);
    CHECK(std::filesystem::file_size(dir / "dump" / "heap.bin") == 0);
    std::filesystem::remove_all(dir);
}

TEST_CASE("a reference from another host build is refused before the run starts (spec M4b-R6)") {
    const std::filesystem::path dir = std::filesystem::temp_directory_path() / "jsrf_test_frame_lockstep_build";
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir);
    LockstepHeader other_build = header();
    other_build.host_sha1 = std::string(40, 'c');
    std::ofstream(dir / "reference.txt", std::ios::binary) << format_header(other_build);
    FakeGuest g;
    LockstepOptions options;
    options.hash_compare = dir / "reference.txt";
    std::string err;
    CHECK(FrameLockstep::create(options, header(), g.env(), err) == nullptr);
    CHECK(err == "--hash-compare " + (dir / "reference.txt").string() + ": host-sha1: reference " + std::string(40, 'c') +
                     ", this run " + std::string(40, 'b'));
    std::filesystem::remove_all(dir);
}

TEST_CASE("a reference with a different header is refused before the run starts (spec M4b-D9)") {
    const std::filesystem::path dir = std::filesystem::temp_directory_path() / "jsrf_test_frame_lockstep_header";
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir);
    LockstepHeader cold = header();
    cold.zcache_warm = false;
    std::ofstream(dir / "reference.txt", std::ios::binary) << format_header(cold);
    FakeGuest g;
    LockstepOptions options;
    options.hash_compare = dir / "reference.txt";
    std::string err;
    CHECK(FrameLockstep::create(options, header(), g.env(), err) == nullptr);
    CHECK(err == "--hash-compare " + (dir / "reference.txt").string() + ": zcache: reference cold, this run warm");
    std::filesystem::remove_all(dir);
}

TEST_CASE("a poke through a pointer writes behind it, and is skipped when the pointer is 0 or leads nowhere") {
    const std::filesystem::path dir = std::filesystem::temp_directory_path() / "jsrf_test_poke_pointer";
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir);
    FakeGuest g;
    const uint32_t object = 0x0022E600;   // the "object" the pointer at 0x0022E5A0 points to
    std::memcpy(g.at(0x0022E5A0), &object, 4);
    LockstepOptions options;
    options.hash_log = dir / "h.txt";
    options.pokes = {Poke{0x0022E5A0, 0x80000001, 1, 0x10, true},   // *0x0022E5A0+0x10
                     Poke{0x0022E5A4, 0x1, 1, 0x10, true},          // a null pointer
                     Poke{0x0022E5A8, 0x1, 1, 0x0, true}};          // a pointer to memory that is not the guest's
    const uint32_t nowhere = 0x50000000;
    std::memcpy(g.at(0x0022E5A8), &nowhere, 4);
    std::string err;
    std::unique_ptr<FrameLockstep> lockstep = FrameLockstep::create(options, header(), g.env(), err);
    REQUIRE_MESSAGE(lockstep, err);
    lockstep->on_frame(1);
    uint32_t written = 0;
    std::memcpy(&written, g.at(object + 0x10), 4);
    CHECK(written == 0x80000001u);
    const auto logged = [&](const std::string& line) {
        return std::find(g.lines.begin(), g.lines.end(), line) != g.lines.end();
    };
    CHECK(logged("lockstep: poked 0x0022E610 (*0x0022E5A0+0x10) = 0x80000001 at frame 1"));
    CHECK(logged("lockstep: poke *0x0022E5A4+0x10 at frame 1 skipped: the pointer is 0"));
    CHECK(logged("lockstep: poke *0x0022E5A8+0x0 at frame 1 skipped: 0x50000000 is not committed guest memory"));
    lockstep.reset();
    std::filesystem::remove_all(dir);
}

TEST_CASE("a poke through a pointer may write into a committed heap run") {
    const std::filesystem::path dir = std::filesystem::temp_directory_path() / "jsrf_test_poke_heap";
    std::filesystem::remove_all(dir);
    std::filesystem::create_directories(dir);
    FakeGuest g;
    std::vector<uint8_t> heap(0x1000);   // a committed run at 0x12000000, as the game object's heap is
    const uint32_t heap_base = 0x12000000;
    const uint32_t object = heap_base + 0x100;
    std::memcpy(g.at(0x0022E5A0), &object, 4);
    LockstepEnv env = g.env();
    const auto globals_bytes = env.bytes;
    env.bytes = [&, globals_bytes](uint32_t address, uint32_t size) -> const uint8_t* {
        if (address >= heap_base && address + size <= heap_base + heap.size()) return &heap[address - heap_base];
        return globals_bytes(address, size);
    };
    const auto globals_dword = env.writable_dword;
    env.writable_dword = [&, globals_dword](uint32_t address) -> uint32_t* {
        if (address >= heap_base && address < heap_base + heap.size())
            return reinterpret_cast<uint32_t*>(&heap[address - heap_base]);
        return globals_dword(address);
    };
    env.heap_runs = [&] { return std::vector<xkrnl::MemoryRun>{{heap_base, uint32_t(heap.size())}}; };
    LockstepOptions options;
    options.hash_log = dir / "h.txt";
    options.pokes = {Poke{0x0022E5A0, 0x80000001, 1, 0x34, true}};   // *0x0022E5A0+0x34: inside the run
    std::string err;
    std::unique_ptr<FrameLockstep> lockstep = FrameLockstep::create(options, header(), env, err);
    REQUIRE_MESSAGE(lockstep, err);
    lockstep->on_frame(1);
    uint32_t written = 0;
    std::memcpy(&written, &heap[0x100 + 0x34], 4);
    CHECK(written == 0x80000001u);
    lockstep.reset();
    std::filesystem::remove_all(dir);
}
