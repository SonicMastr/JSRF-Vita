// The native collision gather, 0x000163D0 (host_native/runtime/collision_gather.h), on hand-built collision objects
// with fake helpers, and its installer. The expectations are worked by hand from the original's behaviour as the body
// documents it: which triangles and grid objects a query collects, the record each produces, the helper calls with
// their return addresses, the stack frame and the fallback to the original.
#include <doctest/doctest.h>
#include <collision_gather.h>
#include <collision_gather_install.h>
#include <game/recomp/ops.h>
#include <game/recomp/runtime.h>
#include <matrix/matrix.h>
#include <overrides.h>

#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

namespace {
using game::recomp::Cpu;
using game::recomp::load32;
namespace cg = native::collision_gather;

// --- has_reserved_selector -----------------------------------------------------------------------------------------

// The six two-bit vertex selectors at bits 16..27, read one by one as 0x000165EF..0x00016666 shift them.
bool any_selector_is_three(uint32_t flags) {
    for (unsigned field = 0; field < 6; ++field)
        if (((flags >> (16 + 2 * field)) & 3) == 3) return true;
    return false;
}

}  // namespace

TEST_CASE("collision gather: the reserved-selector test is exactly 'some selector is 3'") {
    // Every selector pattern (4096), under every value of the four material bits and 18 patterns of the low mask bits
    // (none, all, each single bit): the bits outside the selectors never change the answer.
    std::vector<uint32_t> low = {0, 0xFFFF};
    for (unsigned bit = 0; bit < 16; ++bit) low.push_back(1u << bit);
    size_t checks = 0, legal = 0;
    for (uint32_t selectors = 0; selectors < 4096; ++selectors) {
        if (!any_selector_is_three(selectors << 16)) ++legal;
        for (uint32_t material = 0; material < 16; ++material)
            for (uint32_t mask : low) {
                const uint32_t flags = (material << 28) | (selectors << 16) | mask;
                if (cg::has_reserved_selector(flags) != any_selector_is_three(flags)) {
                    FAIL("flags ", flags);
                }
                ++checks;
            }
    }
    CHECK(checks == 4096u * 16u * 18u);
    CHECK(legal == 729);   // 3^6: every selector 0, 1 or 2
}

TEST_CASE("collision gather: the triangle scan finds a reserved selector exactly where the one-by-one test does") {
    // any_reserved_selector reads a packed triangle array (8 bytes a triangle: indices, then flags) four at a time on
    // ARM. It must answer as has_reserved_selector over every triangle, for every count (the tail of fewer than four
    // included), with the reserved one at any position, and for unaligned arrays.
    uint32_t state = 0x13579BDFu;
    const auto next = [&state] {
        state = state * 1664525u + 1013904223u;
        return state;
    };
    for (uint32_t count = 0; count <= 37; ++count) {
        for (int trial = 0; trial < 40; ++trial) {
            std::vector<uint8_t> bytes(count * 8 + 4);
            const size_t offset = size_t(trial % 4);   // 0..3 bytes of misalignment
            bool expected = false;
            for (uint32_t t = 0; t < count; ++t) {
                // Mostly legal flags (each selector 0..2), sometimes one reserved selector.
                uint32_t flags = next() & 0xF000FFFFu;
                for (unsigned field = 0; field < 6; ++field) flags |= (next() % 3) << (16 + 2 * field);
                if (next() % 50 == 0) flags |= 3u << (16 + 2 * (next() % 6));
                const uint32_t indices = next();
                std::memcpy(bytes.data() + offset + t * 8, &indices, 4);
                std::memcpy(bytes.data() + offset + t * 8 + 4, &flags, 4);
                expected = expected || cg::has_reserved_selector(flags);
            }
            if (cg::any_reserved_selector(bytes.data() + offset, count) != expected) {
                FAIL("count ", count, " trial ", trial);
            }
        }
    }
}

// --- The body, on a hand-built scene -------------------------------------------------------------------------------

namespace {

// Guest addresses, many deliberately unaligned (the original reads them with unaligned MOVs).
constexpr uint32_t kGuestBytes = 0x280000;   // past the matrix stack's globals at 0x00264C04
constexpr uint32_t kObject = 0x4003, kQuery = 0x6003, kList = 0x8003, kMesh = 0x8803;
constexpr uint32_t kGroups = 0x9003, kLeaves = 0xA003, kTriangles = 0xC003;
constexpr uint32_t kSourceVertices = 0x18000, kVertices = 0x20000, kAlternateVertices = 0x26000;
constexpr uint32_t kResults = 0x200000, kObjectList = 0x1F0003;
constexpr uint32_t kGridList = 0x80003, kGridObject = 0x81003, kGrid = 0x82003;
constexpr uint32_t kGridItems = 0x85003, kBounds = 0x86003;
constexpr uint32_t kMatrixCell = 0x90000, kMatrix = 0x91000;
constexpr uint32_t kStack = 0x27F008;   // ESP at entry, before the alignment skew
constexpr uint32_t kCallerReturn = 0x13572468;

// What a scene holds. The defaults: one query box [-1.25, 1.25]^3, one list node, one group, one leaf of 17
// triangles whose vertices 0..2 are (-0.5,-0.5,-0.5), (0.5,0.5,0.5), (0,0,0), each triangle (0, 1, 2) with selectors
// picking vertex 0 for the minima and vertex 1 for the maxima, mask 1 and material (i % 16).
struct Scene {
    size_t triangles = 17;
    unsigned queries = 1, lists = 1, groups = 1, leaves = 1, vertex_count = 3;
    bool grid = false;           // the query's grid flag 0x4000, and one grid object
    bool empty_hierarchy = false;
    float query_low = -1.25f, query_high = 1.25f;
    unsigned leaf_box_axis = 6;  // a leaf box coordinate (overlap()'s order) replaced by leaf_box_bits
    uint32_t leaf_box_bits = 0;
    unsigned selector_three = 6; // a selector set to 3
    uint32_t stack_skew = 0;
    uint16_t control = 0x027F;
};

struct HelperCall {
    uint32_t target, ret, ecx, edx, esp;
    bool operator==(const HelperCall& o) const {
        return target == o.target && ret == o.ret && ecx == o.ecx && edx == o.edx && esp == o.esp;
    }
};
std::vector<HelperCall> g_calls;
unsigned g_original_calls = 0;
unsigned g_leaf_entries = 0;      // returns to 0x1654C: the packed loop is next
enum class HookMode { None, Tracked, Replace, Disable, DescriptorReload, HelperToggle };
HookMode g_mode = HookMode::None;

void write_float(uint32_t address, float value) { game::recomp::store_f32(address, value); }
void write_word(uint32_t address, uint32_t value) { game::recomp::store32(address, value); }

// The frame the body works in: PUSH EBP; AND ESP,-8; SUB ESP,50; four pushes.
uint32_t frame_of(uint32_t entry_esp) { return ((entry_esp - 4) & ~7u) - 0x60; }

void box(uint32_t address, float low, float high) {
    for (unsigned i = 0; i < 3; ++i) {
        write_float(address + i * 4, low);
        write_float(address + 12 + i * 4, high);
    }
}

// The fake helpers. The matrix ones only return (their arithmetic is the matrix rows' business; the vertex buffer
// is already filled); floor and ceil (cdecl, a double argument) leave the result in ST0, as the CRT's do.
void track(uint32_t address, uint32_t size);
void fake_call(Cpu& c, uint32_t target, uint32_t ret) {
    c.esp -= 4;
    write_word(c.esp, ret);
    g_calls.push_back({target, ret, c.ecx, c.edx, c.esp});
    if (target == 0x17C61D || target == 0x17C54F) {
        const double value = game::recomp::load_f64(c.esp + 4);
        c.st0 = target == 0x17C61D ? std::floor(value) : std::ceil(value);
        c.returns_float = 1;
    }
    c.esp += 4;
    if (ret == 0x1654C) {
        ++g_leaf_entries;
        // Toggle the hook between leaves: null for odd leaves, tracking for even ones.
        if (g_mode == HookMode::HelperToggle) game::recomp::g_write_hook = g_leaf_entries % 2 ? nullptr : &track;
    }
}
void fake_original(Cpu& c) {
    ++g_original_calls;
    c.esp += 4;
}
const cg::Bindings kBindings = {&fake_call, &fake_original, kGuestBytes};

// The write hooks: the address, and the bytes there before the write.
struct Write {
    uint32_t address, size, before;
};
std::vector<Write> g_writes;
unsigned g_second_writes = 0;
uint32_t g_packed_frame = 0;
bool g_mutated = false;
void second_track(uint32_t address, uint32_t size) {
    ++g_second_writes;
    g_writes.push_back({address, size, load32(address)});
}
void track(uint32_t address, uint32_t size) {
    g_writes.push_back({address, size, load32(address)});
    if (g_mutated) return;
    if (g_mode == HookMode::Replace && address == g_packed_frame + 0x2C) {
        g_mutated = true;
        game::recomp::g_write_hook = &second_track;
    } else if (g_mode == HookMode::Disable && address == g_packed_frame + 0x2C) {
        g_mutated = true;
        game::recomp::g_write_hook = nullptr;
    } else if (g_mode == HookMode::DescriptorReload && address == kResults + 0x2C) {
        // The first box coordinate is already loaded when its write is announced; the others must be reloaded from
        // the object's (now changed) vertex buffer pointer.
        g_mutated = true;
        write_word(kObject + 0x10A8, kAlternateVertices);
    }
}

struct Run {
    std::vector<uint8_t> memory;
    Cpu cpu{};
    bool native = false;
    std::vector<HelperCall> calls;
    std::vector<Write> writes;
};

struct Guest {
    std::vector<uint8_t> memory = std::vector<uint8_t>(kGuestBytes, 0xA5);
    uintptr_t previous_base = xmem::base();
    Guest() { xmem::set_base(reinterpret_cast<uintptr_t>(memory.data())); }
    ~Guest() {
        game::recomp::g_write_hook = nullptr;
        xmem::set_base(previous_base);
    }
};

void build(const Scene& s) {
    std::fill_n(xmem::host<uint8_t>(kResults), 0x40000, uint8_t(0xA5));
    write_word(kObject + 0x10, s.empty_hierarchy || !s.lists ? 0 : kList);
    write_word(kObject + 0x14, s.grid ? kGridList : 0);
    write_word(kObject + 0x1C, s.queries ? kQuery : 0);
    write_word(kObject + 0x38, 0xAAAAAAAA);
    write_word(kObject + 0x3C, 0xBBBBBBBB);
    write_word(kObject + 0x48, kResults);
    write_word(kObject + 0x4C, kObjectList);
    write_word(kObject + 0x1098, kVertices);
    write_word(kObject + 0x10A0, 16);
    write_word(kObject + 0x10A4, 16);
    write_word(kObject + 0x10A8, kVertices);
    for (unsigned q = 0; q < s.queries; ++q) {
        const uint32_t a = kQuery + q * 0x50;
        write_word(a, s.grid ? 0x4001 : 1);   // mask 1, and the grid flag
        box(a + 8, s.query_low, s.query_high);
        for (uint32_t i = 0x20; i < 0x30; i += 4) write_word(a + i, 0);
        write_word(a + 0x40, q + 1 < s.queries ? a + 0x50 : 0);
    }
    for (unsigned n = 0; n < s.lists; ++n) {
        write_word(kList + n * 8, kMesh);
        write_word(kList + n * 8 + 4, n + 1 < s.lists ? kList + (n + 1) * 8 : 0);
    }
    write_word(kMesh, kGroups);
    write_word(kMesh + 4, s.groups);
    for (unsigned g = 0; g < s.groups; ++g) {
        box(kGroups + g * 0x20, -10.0f, 10.0f);
        write_word(kGroups + g * 0x20 + 0x18, kLeaves);
        write_word(kGroups + g * 0x20 + 0x1C, s.leaves);
    }
    write_word(game::matrix::kCurrentCellPointer, kMatrixCell);
    write_word(kMatrixCell, kMatrix);
    constexpr unsigned box_offsets[6] = {0, 12, 8, 20, 4, 16};
    for (unsigned l = 0; l < s.leaves; ++l) {
        const uint32_t a = kLeaves + l * 0x70;
        box(a, -9.0f, 9.0f);
        if (s.leaf_box_axis < 6) write_word(a + box_offsets[s.leaf_box_axis], s.leaf_box_bits);
        write_word(a + 0x58, kSourceVertices);
        write_word(a + 0x5C, s.vertex_count);
        write_word(a + 0x60, kTriangles);
        write_word(a + 0x64, uint32_t(s.triangles));
    }
    const float coordinates[3] = {-0.5f, 0.5f, 0.0f};
    for (uint32_t v = 0; v < 3; ++v)
        for (uint32_t axis = 0; axis < 4; ++axis) {
            write_float(kVertices + v * 16 + axis * 4, axis == 3 ? 1.0f : coordinates[v]);
            write_float(kAlternateVertices + v * 16 + axis * 4, axis == 3 ? 1.0f : coordinates[v] * 1.5f);
        }
    for (size_t i = 0; i < s.triangles; ++i) {
        // Selector fields at 16, 18, 20, 22, 24, 26: min x, max x, min y, max y, min z, max z (packed_triangles).
        uint32_t selectors = (1u << 18) | (1u << 22) | (1u << 26);
        if (s.selector_three < 6) selectors |= 3u << (16 + 2 * s.selector_three);
        write_word(kTriangles + uint32_t(i) * 8, 0 | (1u << 10) | (2u << 20));
        write_word(kTriangles + uint32_t(i) * 8 + 4, (uint32_t(i % 16) << 28) | selectors | 1);
    }
    // The grid: 1024 buckets of three objects; objects 0 and 2 overlap the default query, object 1 does not.
    write_word(kGridList, kGridObject);
    write_word(kGridList + 4, 0);
    write_word(kGridObject, kGrid);
    for (uint32_t i = 0; i < 1024; ++i) {
        write_word(kGrid + i * 8, kGridItems);
        write_word(kGrid + i * 8 + 4, 3);
    }
    for (uint32_t i = 0; i < 3; ++i) {
        write_word(kGridItems + i * 4, kBounds + i * 0x30);
        box(kBounds + i * 0x30 + 12, i == 1 ? 20.0f : -0.25f, i == 1 ? 21.0f : 0.25f);
    }
    write_word(kStack + s.stack_skew, kCallerReturn);
}

Cpu entry(const Scene& s) {
    Cpu c{};
    c.eax = 0x87654321; c.ecx = kObject; c.edx = 0xABCDEF12; c.ebx = 0x2468ACE0;
    c.esp = kStack + s.stack_skew; c.ebp = 0x13579BDF; c.esi = 0x55AAAA55; c.edi = 0xFACEFEED;
    c.returns_float = 1; c.st0 = -123.75; c.x87_control = s.control; c.x87_status = 0;
    return c;
}

Run run(const Scene& s, HookMode mode = HookMode::None, game::recomp::Function original = nullptr) {
    Guest guest;
    build(s);
    Run r;
    r.cpu = entry(s);
    g_calls.clear();
    g_writes.clear();
    g_original_calls = 0;
    g_leaf_entries = 0;
    g_second_writes = 0;
    g_mutated = false;
    g_mode = mode;
    g_packed_frame = frame_of(r.cpu.esp);
    game::recomp::g_write_hook = mode == HookMode::None ? nullptr : &track;
    cg::Bindings bindings = kBindings;
    if (original) bindings.original = original;
    r.native = cg::run(r.cpu, bindings);
    game::recomp::g_write_hook = nullptr;
    r.memory = guest.memory;
    r.calls = g_calls;
    r.writes = g_writes;
    return r;
}

uint32_t word_at(const Run& r, uint32_t address) {
    uint32_t v;
    std::memcpy(&v, &r.memory[address], 4);
    return v;
}

// The registers the caller keeps, and RET 0.
void check_return(const Run& r, const Scene& s) {
    const Cpu before = entry(s);
    CHECK(r.cpu.esp == before.esp + 4);
    CHECK(r.cpu.ebx == before.ebx);
    CHECK(r.cpu.ebp == before.ebp);
    CHECK(r.cpu.esi == before.esi);
    CHECK(r.cpu.edi == before.edi);
    CHECK(r.cpu.returns_float == 0);
    CHECK(r.cpu.x87_control == s.control);
}

uint32_t result_count(const Scene& s) {
    return uint32_t(s.triangles) * s.leaves * s.queries * s.groups * s.lists;
}

}  // namespace

TEST_CASE("collision gather: no query runs natively and only saves, clears and restores") {
    Scene s;
    s.queries = 0;
    const Run r = run(s);
    CHECK(r.native);
    check_return(r, s);
    CHECK(r.calls.empty());
    CHECK(word_at(r, kObject + 0x38) == 0);
    CHECK(word_at(r, kObject + 0x3C) == 0);
    // The saves: EBP at entry - 4, then EBX, EBP (the frame pointer), ESI, EDI below the aligned 0x50 bytes.
    const uint32_t aligned = ((kStack - 4) & ~7u) - 0x50;
    CHECK(word_at(r, kStack - 4) == 0x13579BDF);
    CHECK(word_at(r, aligned - 4) == 0x2468ACE0);
    CHECK(word_at(r, aligned - 8) == kStack - 4);
    CHECK(word_at(r, aligned - 12) == 0x55AAAA55);
    CHECK(word_at(r, aligned - 16) == 0xFACEFEED);
}

TEST_CASE("collision gather: a query with an empty hierarchy runs natively and still converts its grid bounds") {
    Scene s;
    s.empty_hierarchy = true;
    const Run r = run(s);
    CHECK(r.native);
    check_return(r, s);
    // 0x00016819..0x00016871: floor, floor, ceil, ceil, even without the grid flag; ECX as _ftol left it.
    REQUIRE(r.calls.size() == 4);
    const uint32_t frame = frame_of(kStack);
    const uint32_t targets[] = {0x17C61D, 0x17C61D, 0x17C54F, 0x17C54F};
    const uint32_t returns[] = {0x16827, 0x16839, 0x1684B, 0x16869};
    for (size_t i = 0; i < 4; ++i) {
        CAPTURE(i);
        CHECK(r.calls[i].target == targets[i]);
        CHECK(r.calls[i].ret == returns[i]);
        CHECK(r.calls[i].esp == frame - 12);   // the 8-byte argument below the frame, then the return address
    }
    CHECK(word_at(r, kObject + 0x38) == 0);
    CHECK(word_at(r, kQuery + 0x24) == 0);
    // The cells: floor(-1.25) = -2 and ceil(1.25) = 2, each SAR 7: -1 and 0, kept in the frame.
    CHECK(word_at(r, frame + 0x20) == 0);            // max z cell
    CHECK(word_at(r, frame + 0x1C) == 0xFFFFFFFF);   // min x cell
    CHECK(word_at(r, frame + 0x2C) == 0);            // max x cell
}

TEST_CASE("collision gather: each overlapping leaf transforms its vertices through the four matrix helpers") {
    Scene s;
    s.leaves = 2;
    const Run r = run(s);
    REQUIRE(r.native);
    check_return(r, s);
    const uint32_t frame = frame_of(kStack);
    REQUIRE(r.calls.size() == 2 * 4 + 4);
    for (unsigned l = 0; l < 2; ++l) {
        CAPTURE(l);
        const HelperCall* c = &r.calls[l * 4];
        const uint32_t leaf = kLeaves + l * 0x70;
        CHECK(c[0].target == 0x1BA9C0); CHECK(c[0].ret == 0x16528); CHECK(c[0].esp == frame - 4);
        CHECK(c[1].target == 0x1BA8F0); CHECK(c[1].ret == 0x16530); CHECK(c[1].ecx == leaf + 0x18);
        CHECK(c[2].target == 0x1BABA0); CHECK(c[2].ret == 0x16547); CHECK(c[2].ecx == kObject + 0x1098);
        CHECK(c[2].edx == 3);   // the leaf's vertex count
        CHECK(c[3].target == 0x1BAA50); CHECK(c[3].ret == 0x1654C);
    }
    CHECK(word_at(r, kObject + 0x109C) == kSourceVertices);   // the descriptor's source, set before the transform
    CHECK(r.calls[8].target == 0x17C61D);
}

TEST_CASE("collision gather: every overlapping triangle appends a record in order") {
    Scene s;
    s.queries = 2;
    s.leaves = 2;
    s.groups = 2;
    s.lists = 2;
    s.triangles = 5;
    const Run r = run(s);
    REQUIRE(r.native);
    check_return(r, s);
    const uint32_t count = result_count(s);
    CHECK(word_at(r, kObject + 0x38) == count);
    for (uint32_t i = 0; i < count; ++i) {
        CAPTURE(i);
        const uint32_t record = kResults + i * 0x108;
        // The three vertices' coordinates as bits, the mask, the material, the box, and the cleared flag.
        const float coordinates[3] = {-0.5f, 0.5f, 0.0f};
        for (uint32_t v = 0; v < 3; ++v)
            for (uint32_t axis = 0; axis < 3; ++axis)
                CHECK(word_at(r, record + v * 12 + axis * 4) == game::recomp::bits_of(coordinates[v]));
        CHECK(word_at(r, record + 0x24) == 1);
        CHECK(word_at(r, record + 0x28) == (i % s.triangles) % 16);
        CHECK(word_at(r, record + 0x2C) == game::recomp::bits_of(-0.5f));   // min x, y, z
        CHECK(word_at(r, record + 0x38) == game::recomp::bits_of(0.5f));    // max x, y, z
        CHECK(word_at(r, record + 0x40) == game::recomp::bits_of(0.5f));
        CHECK(word_at(r, record + 0x44) == 0);
    }
    // Each query: its first record and its count.
    const uint32_t per_query = count / 2;
    CHECK(word_at(r, kQuery + 0x20) == kResults);
    CHECK(word_at(r, kQuery + 0x24) == per_query);
    CHECK(word_at(r, kQuery + 0x50 + 0x20) == kResults + per_query * 0x108);
    CHECK(word_at(r, kQuery + 0x50 + 0x24) == per_query);
    // The packed loop's frame scratch after the last triangle (0x0001656D..0x000165EB). Its counter at +0x2C is
    // overwritten afterwards by the grid's bounds.
    const uint32_t frame = frame_of(kStack);
    CHECK(word_at(r, frame + 0x38) == kTriangles + (uint32_t(s.triangles) - 1) * 8);
    CHECK(word_at(r, frame + 0x3C) == 0);
    CHECK(word_at(r, frame + 0x40) == 1);
    CHECK(word_at(r, frame + 0x44) == 2);
    CHECK(word_at(r, frame + 0x50) == 0);
    CHECK(word_at(r, frame + 0x54) == 1);
    CHECK(word_at(r, frame + 0x58) == 0);
    CHECK(word_at(r, frame + 0x5C) == 1);
}

TEST_CASE("collision gather: the grid collects each overlapping object of each wrapped cell") {
    Scene s;
    s.grid = true;
    s.empty_hierarchy = true;
    const Run r = run(s);
    REQUIRE(r.native);
    check_return(r, s);
    // Cells -1..0 in x and in z: four buckets, each giving objects 0 and 2 (object 1 lies outside the query).
    CHECK(word_at(r, kObject + 0x3C) == 8);
    for (uint32_t i = 0; i < 8; ++i) CHECK(word_at(r, kObjectList + i * 4) == kBounds + (i % 2 ? 0x60 : 0));
    CHECK(word_at(r, kQuery + 0x28) == kObjectList);
    CHECK(word_at(r, kQuery + 0x2C) == 8);
}

TEST_CASE("collision gather: a rejected box writes the scratch and the box but no record") {
    Scene s;
    s.query_low = 2.0f;   // the query lies inside the leaf box but above every triangle's box
    s.query_high = 3.0f;
    const Run r = run(s);
    REQUIRE(r.native);
    CHECK(word_at(r, kObject + 0x38) == 0);
    CHECK(word_at(r, kQuery + 0x20) == 0);
    const uint32_t frame = frame_of(kStack);
    CHECK(word_at(r, frame + 0x38) == kTriangles + (uint32_t(s.triangles) - 1) * 8);
    CHECK(word_at(r, frame + 0x44) == 2);
    // The triangle's box was written into the next record's slot before the test.
    CHECK(word_at(r, kResults + 0x2C) == game::recomp::bits_of(-0.5f));
    CHECK(word_at(r, kResults) == 0xA5A5A5A5);   // but no coordinates
}

TEST_CASE("collision gather: a rejected mask writes only the triangle pointer and the counter") {
    Scene s;
    Guest g;
    build(s);
    write_word(kQuery, 2);   // mask 2: no triangle (mask 1) matches
    Cpu c = entry(s);
    REQUIRE(cg::run(c, kBindings));
    const uint32_t frame = frame_of(kStack);
    CHECK(load32(kObject + 0x38) == 0);
    CHECK(load32(frame + 0x38) == kTriangles + (uint32_t(s.triangles) - 1) * 8);
    CHECK(load32(frame + 0x3C) == 0xA5A5A5A5);   // 0x00016587: not reached
    CHECK(load32(kResults + 0x2C) == 0xA5A5A5A5);
}

TEST_CASE("collision gather: a selector of 3 in any field falls back to the original before any write") {
    for (unsigned field = 0; field < 6; ++field) {
        CAPTURE(field);
        Scene s;
        s.selector_three = field;
        Guest g;
        build(s);
        const std::vector<uint8_t> initial = g.memory;
        Cpu c = entry(s);
        g_original_calls = 0;
        g_calls.clear();
        CHECK_FALSE(cg::run(c, kBindings));
        CHECK(g_original_calls == 1);
        CHECK(g_calls.empty());
        CHECK(c.esp == kStack + 4);   // the fake original's RET
        CHECK(g.memory == initial);
    }
}

namespace {
// Builds the default scene, applies `change`, and expects the original to run.
template <typename Change>
void expect_fallback(Change change) {
    Scene s;
    Guest g;
    build(s);
    Cpu c = entry(s);
    change(c);
    const std::vector<uint8_t> initial = g.memory;
    g_original_calls = 0;
    CHECK_FALSE(cg::run(c, kBindings));
    CHECK(g_original_calls == 1);
    CHECK(g.memory == initial);
}
}  // namespace

TEST_CASE("collision gather: metadata it cannot keep stable falls back to the original") {
    const uint32_t frame = frame_of(kStack);
    SUBCASE("no object") { expect_fallback([](Cpu& c) { c.ecx = 0; }); }
    SUBCASE("an object past guest memory") { expect_fallback([](Cpu& c) { c.ecx = kGuestBytes - 0x100; }); }
    SUBCASE("a stack too low for the frame") { expect_fallback([](Cpu& c) { c.esp = 0x100; }); }
    SUBCASE("a query list that never ends") { expect_fallback([](Cpu&) { write_word(kQuery + 0x40, kQuery); }); }
    SUBCASE("a query past guest memory") {
        expect_fallback([](Cpu&) { write_word(kObject + 0x1C, kGuestBytes - 0x10); });
    }
    SUBCASE("a descriptor writing elsewhere") {
        expect_fallback([](Cpu&) { write_word(kObject + 0x1098, kVertices + 16); });
    }
    SUBCASE("a destination stride other than 16") { expect_fallback([](Cpu&) { write_word(kObject + 0x10A0, 32); }); }
    SUBCASE("a source stride other than 16") { expect_fallback([](Cpu&) { write_word(kObject + 0x10A4, 12); }); }
    SUBCASE("a vertex buffer in the stack frame") {
        // Alias layout 3: the transformed vertices would land in the frame the body writes.
        expect_fallback([frame](Cpu&) {
            write_word(kObject + 0x10A8, frame - 0x100);
            write_word(kObject + 0x1098, frame - 0x100);
        });
    }
    SUBCASE("a matrix outside guest memory") {
        expect_fallback([](Cpu&) { write_word(kMatrixCell, kGuestBytes); });
    }
    SUBCASE("a matrix inside the vertex buffer") { expect_fallback([](Cpu&) { write_word(kMatrixCell, kVertices); }); }
    SUBCASE("a query inside the vertex buffer") {
        expect_fallback([](Cpu&) {
            for (uint32_t i = 0; i < 0x44; i += 4) write_word(kVertices + 0x100 + i, load32(kQuery + i));
            write_word(kObject + 0x1C, kVertices + 0x100);
        });
    }
    SUBCASE("a node list that never ends") { expect_fallback([](Cpu&) { write_word(kList + 4, kList); }); }
    SUBCASE("a mesh past guest memory") { expect_fallback([](Cpu&) { write_word(kList, kGuestBytes - 4); }); }
    SUBCASE("too many groups") { expect_fallback([](Cpu&) { write_word(kMesh + 4, 65537); }); }
    SUBCASE("too many leaves") { expect_fallback([](Cpu&) { write_word(kGroups + 0x1C, 65537); }); }
    SUBCASE("too many triangles") { expect_fallback([](Cpu&) { write_word(kLeaves + 0x64, 1048577); }); }
    SUBCASE("no vertices") { expect_fallback([](Cpu&) { write_word(kLeaves + 0x5C, 0); }); }
    SUBCASE("more vertices than ten-bit indices reach") {
        expect_fallback([](Cpu&) { write_word(kLeaves + 0x5C, 1025); });
    }
    SUBCASE("source vertices past guest memory") {
        expect_fallback([](Cpu&) { write_word(kLeaves + 0x58, kGuestBytes - 16); });
    }
    SUBCASE("an output past guest memory") {
        expect_fallback([](Cpu&) { write_word(kObject + 0x48, kGuestBytes - 0x200); });
    }
    SUBCASE("an output over the object") { expect_fallback([](Cpu&) { write_word(kObject + 0x48, kObject - 0x100); }); }
    SUBCASE("an output over the stack frame") {
        expect_fallback([frame](Cpu&) { write_word(kObject + 0x48, frame - 0x800); });
    }
    SUBCASE("an output over the triangles (alias layout 1)") {
        expect_fallback([](Cpu&) { write_word(kObject + 0x48, kTriangles); });
    }
    SUBCASE("triangles in the stack frame (alias layout 2)") {
        expect_fallback([frame](Cpu&) {
            write_word(frame + 0x50, load32(kTriangles));
            write_word(frame + 0x54, load32(kTriangles + 4));
            write_word(kLeaves + 0x60, frame + 0x50);
            write_word(kLeaves + 0x64, 1);
        });
    }
    SUBCASE("triangles inside the vertex buffer") {
        expect_fallback([](Cpu&) {
            write_word(kVertices + 0x400, load32(kTriangles));
            write_word(kVertices + 0x404, load32(kTriangles + 4));
            write_word(kLeaves + 0x60, kVertices + 0x400);
            write_word(kLeaves + 0x64, 1);
        });
    }
}

TEST_CASE("collision gather: exceptional box coordinates follow the x87 compare at every stack skew and rounding") {
    // A leaf box coordinate (overlap()'s order: min x, max x, min z, max z, min y, max y) is replaced. A minimum
    // passes unless above the query's maximum; a maximum passes unless below the query's minimum; unordered (NaN)
    // passes both; so does equality (1.25 and -1.25 meet the query's faces). A denormal sets DE. Rounding control and
    // stack alignment change nothing but the frame's place.
    const uint32_t values[] = {0x7FC12345u, 0xFFC54321u, 0x7F812345u, 1u,          0x80000001u, 0x7F800000u,
                               0xFF800000u, 0x80000000u, 0x00000000u, 0x3FA00000u, 0xBFA00000u};
    const uint32_t skews[] = {0, 1, 4, 7};
    const uint16_t controls[] = {0x027F, 0x067F, 0x0A7F, 0x0E7F};
    for (uint32_t bits : values)
        for (unsigned axis = 0; axis < 6; ++axis) {
            const bool minimum = axis % 2 == 0;
            const bool rejected = (minimum && bits == 0x7F800000u) || (!minimum && bits == 0xFF800000u);
            const bool denormal = bits == 1u || bits == 0x80000001u;
            std::vector<uint8_t> reference;
            for (uint32_t skew : skews)
                for (uint16_t control : controls) {
                    CAPTURE(bits);
                    CAPTURE(axis);
                    CAPTURE(skew);
                    CAPTURE(control);
                    Scene s;
                    s.leaf_box_axis = axis;
                    s.leaf_box_bits = bits;
                    s.stack_skew = skew;
                    s.control = control;
                    s.grid = true;
                    const Run r = run(s);
                    REQUIRE(r.native);
                    check_return(r, s);
                    CHECK(word_at(r, kObject + 0x38) == (rejected ? 0u : uint32_t(s.triangles)));
                    CHECK(((r.cpu.x87_status & game::recomp::kX87Denormal) != 0) == denormal);
                    // Everything but the stack is the same whatever the skew and rounding.
                    std::vector<uint8_t> outside(r.memory.begin(), r.memory.begin() + (kStack - 0x400));
                    if (reference.empty())
                        reference = outside;
                    else
                        CHECK(outside == reference);
                }
        }
}

TEST_CASE("collision gather: the last box coordinate goes through the x87, the others are copied as bits") {
    // A signalling NaN in vertex 1's z (the maximum z, selected by bits 26..27) is quieted by FLD/FSTP
    // (0x00016673..0x00016681); vertex 1's x and y are copied unchanged.
    Scene s;
    Guest g;
    build(s);
    write_word(kVertices + 16 + 0, 0x7F812345u);
    write_word(kVertices + 16 + 8, 0x7F812345u);
    Cpu c = entry(s);
    REQUIRE(cg::run(c, kBindings));
    CHECK(load32(kResults + 0x2C + 12) == 0x7F812345u);   // max x: bits
    CHECK(load32(kResults + 0x2C + 20) == 0x7FC12345u);   // max z: quieted
    CHECK(load32(kResults) == game::recomp::bits_of(-0.5f));   // vertex 0's x in the record
}

TEST_CASE("collision gather: a write hook sees every write before it, and the memory is as without one") {
    Scene s;
    s.queries = 2;
    s.leaves = 2;
    s.grid = true;
    const Run plain = run(s);
    const Run hooked = run(s, HookMode::Tracked);
    REQUIRE(plain.native);
    REQUIRE(hooked.native);
    CHECK(plain.memory == hooked.memory);
    CHECK(std::memcmp(&plain.cpu, &hooked.cpu, sizeof(Cpu)) == 0);
    CHECK(plain.calls == hooked.calls);
    CHECK(plain.writes.empty());
    REQUIRE(hooked.writes.size() > 100);
    // The prologue's saves come first, then the cleared counts.
    const uint32_t aligned = ((kStack - 4) & ~7u) - 0x50;
    const uint32_t first[] = {kStack - 4, aligned - 4, aligned - 8, aligned - 12, aligned - 16, kObject + 0x38,
                              kObject + 0x3C};
    for (size_t i = 0; i < 7; ++i) {
        CAPTURE(i);
        CHECK(hooked.writes[i].address == first[i]);
        CHECK(hooked.writes[i].size == 4);
    }
    // Before-write: the first write to each address sees the scene's initial bytes there.
    Guest g;
    build(s);
    std::vector<uint32_t> seen;
    for (const Write& w : hooked.writes) {
        bool first_time = true;
        for (uint32_t a : seen) first_time = first_time && a != w.address;
        if (!first_time) continue;
        seen.push_back(w.address);
        if (w.address >= kStack - 0x400 && w.address < kStack + 8) continue;   // the stack is rebuilt per run
        CHECK(w.before == load32(w.address));
    }
}

TEST_CASE("collision gather: a hook that replaces, clears or changes state mid-call is honoured at once") {
    Scene s;
    s.queries = 2;
    s.leaves = 2;
    const Run plain = run(s);
    SUBCASE("replaced by another hook") {
        const Run r = run(s, HookMode::Replace);
        CHECK(r.memory == plain.memory);
        CHECK(g_second_writes > 20);
    }
    SUBCASE("cleared") {
        const Run r = run(s, HookMode::Disable);
        CHECK(r.memory == plain.memory);
        // Nothing after the clearing write is announced.
        REQUIRE(!r.writes.empty());
        CHECK(r.writes.back().address == frame_of(kStack) + 0x2C);
    }
    SUBCASE("the vertex buffer pointer changed by the hook") {
        const Run r = run(s, HookMode::DescriptorReload);
        // The first coordinate was read before the change; the second (min y) after it, from the new buffer.
        CHECK(word_at(r, kResults + 0x2C) == game::recomp::bits_of(-0.5f));
        CHECK(word_at(r, kResults + 0x30) == game::recomp::bits_of(-0.75f));
    }
    SUBCASE("set and cleared by a helper between leaves") {
        const Run r = run(s, HookMode::HelperToggle);
        CHECK(r.memory == plain.memory);
        // Four leaf visits (two queries, two leaves): the hook is null for the first and third, tracking for the
        // second and fourth, so the triangle-pointer scratch is announced for those two leaves' triangles only.
        const uint32_t frame = frame_of(kStack);
        size_t triangle_writes = 0;
        for (const Write& w : r.writes) triangle_writes += w.address == frame + 0x38;
        CHECK(triangle_writes == 2 * s.triangles);
        CHECK(g_leaf_entries == 4);
    }
}

// --- The installer --------------------------------------------------------------------------------------------------

namespace {
unsigned g_translated_calls = 0, g_floor_calls = 0, g_replacement_floor_calls = 0;
void translated_gather(Cpu& c) {
    ++g_translated_calls;
    c.esp += 4;
}
void translated(Cpu& c) { c.esp += 4; }
void other_owner(Cpu& c) {
    c.eax = 123;
    c.esp += 4;
}
void counted_floor(Cpu& c) {
    ++g_floor_calls;
    c.st0 = 0;
    c.returns_float = 1;
    c.esp += 4;
}
void replacement_floor(Cpu& c) {
    ++g_replacement_floor_calls;
    c.st0 = 0;
    c.returns_float = 1;
    c.esp += 4;
}
void observer(uint32_t, uint32_t) {}

struct GatherTranslation {
    Guest guest;
    // 0x163D0, its six helpers and a neighbour, sorted by address.
    std::array<game::recomp::Function, 8> slots{};
    std::array<game::recomp::DispatchEntry, 8> entries{};
    explicit GatherTranslation(uint32_t gather_ret = 0, bool with_ceil = true) {
        const uint32_t addresses[] = {0x163C0, 0x163D0, 0x17C54F, 0x17C61D, 0x1BA8F0, 0x1BA9C0, 0x1BAA50, 0x1BABA0};
        for (size_t i = 0; i < slots.size(); ++i) {
            slots[i] = &translated;
            entries[i] = {addresses[i], &translated, game::recomp::kEntryFunctionStart, &slots[i], 0};
        }
        slots[1] = entries[1].function = &translated_gather;
        entries[1].ret_bytes = gather_ret;
        slots[2] = entries[2].function = &counted_floor;
        slots[3] = entries[3].function = &counted_floor;
        size_t count = entries.size();
        if (!with_ceil) entries[2].address = 0x17C540;   // no 0x17C54F entry
        game::recomp::set_dispatch(entries.data(), count, "collision gather install fixture");
    }
    ~GatherTranslation() {
        native::clear_overrides();
        game::recomp::set_dispatch(nullptr, 0, "");
        game::recomp::g_write_hook = nullptr;
    }
    void select(bool include_pop = true) {
        using xkrnl::CallConv;
        REQUIRE(native::override_with_game_row(
            0x1BA9C0, xkrnl::portable_adapter<&game::matrix::push, CallConv::Cdecl>(),
            xkrnl::portable_call_shape<&game::matrix::push, CallConv::Cdecl>()));
        REQUIRE(native::override_with_game_row(
            0x1BA8F0, xkrnl::portable_adapter<&game::matrix::load, CallConv::Fastcall>(),
            xkrnl::portable_call_shape<&game::matrix::load, CallConv::Fastcall>()));
        REQUIRE(native::override_with_game_row(
            0x1BABA0, xkrnl::portable_adapter<&game::matrix::transform_points, CallConv::Fastcall>(),
            xkrnl::portable_call_shape<&game::matrix::transform_points, CallConv::Fastcall>()));
        if (include_pop)
            REQUIRE(native::override_with_game_row(
                0x1BAA50, xkrnl::portable_adapter<&game::matrix::pop, CallConv::Cdecl>(),
                xkrnl::portable_call_shape<&game::matrix::pop, CallConv::Cdecl>()));
    }
};
}  // namespace

TEST_CASE("collision gather install: needs the four matrix rows, RET 0 and every helper slot") {
    SUBCASE("without the selected matrix rows it keeps the translation") {
        GatherTranslation t;
        t.select(false);
        bool installed = true;
        std::string error = "stale";
        REQUIRE(native::install_collision_gather(installed, error));
        CHECK_FALSE(installed);
        CHECK(error.empty());
        CHECK(t.slots[1] == &translated_gather);
    }
    SUBCASE("a RET 4 entry is an error") {
        GatherTranslation t(4);
        t.select();
        bool installed = true;
        std::string error;
        CHECK_FALSE(native::install_collision_gather(installed, error));
        CHECK_FALSE(installed);
        CHECK_FALSE(error.empty());
        CHECK(t.slots[1] == &translated_gather);
    }
    SUBCASE("a missing helper is an error") {
        GatherTranslation t(0, false);
        t.select();
        bool installed = true;
        std::string error;
        CHECK_FALSE(native::install_collision_gather(installed, error));
        CHECK_FALSE(error.empty());
    }
    SUBCASE("another owner keeps the slot") {
        GatherTranslation t;
        t.select();
        REQUIRE(native::override_with_function(0x163D0, &other_owner));
        bool installed = true;
        std::string error;
        REQUIRE(native::install_collision_gather(installed, error));
        CHECK_FALSE(installed);
        CHECK(t.slots[1] == &other_owner);
    }
}

TEST_CASE("collision gather install: RET 0 installs, also under a write hook, once, until clear_overrides") {
    GatherTranslation t;
    t.select();
    game::recomp::g_write_hook = &observer;   // fold ruling R2: the body tracks its writes
    bool installed = false;
    std::string error;
    REQUIRE(native::install_collision_gather(installed, error));
    CHECK(installed);
    game::recomp::g_write_hook = nullptr;
    const game::recomp::Function owned = t.slots[1];
    CHECK(owned != &translated_gather);
    REQUIRE(native::install_collision_gather(installed, error));   // idempotent
    CHECK(installed);
    CHECK(t.slots[1] == owned);

    // An unqualified object (none in ECX) runs the translation of the original.
    Cpu c{};
    c.esp = 0x200000;
    c.ecx = 0;
    g_translated_calls = 0;
    owned(c);
    CHECK(g_translated_calls == 1);
    CHECK(c.esp == 0x200004);

    // A query with an empty hierarchy calls floor and ceil through their slots, read at each call.
    Scene s;
    s.empty_hierarchy = true;
    build(s);
    t.slots[3] = &replacement_floor;   // 0x17C61D, replaced after installation
    g_floor_calls = g_replacement_floor_calls = 0;
    Cpu q = entry(s);
    owned(q);
    CHECK(q.esp == kStack + 4);
    CHECK(g_replacement_floor_calls == 2);
    CHECK(g_floor_calls == 2);   // the two ceil calls, 0x17C54F

    native::clear_overrides();
    CHECK(t.slots[1] == &translated_gather);
    t.select();
    REQUIRE(native::install_collision_gather(installed, error));
    CHECK(installed);
}
