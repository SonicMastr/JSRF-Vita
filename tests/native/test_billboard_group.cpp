// The native billboard group's bodies (host_native/runtime/billboard_group.h: 0x000C3A60, 0x000C2FE0, 0x000C29C0; spec
// M18-D8, plan Task T6.2), run with a fake call policy over hand-built groups. The fake records every call (its target,
// the return address on the stack, the registers and the dwords above the return address) and returns as the original
// callees do: the six helpers with RET (math::absolute leaves its argument to the caller and its result in ST0), the
// render-state call with RET 0Ch, the sphere test with RET 8, the model's draw with RET 8 and the children's methods
// with RET. After each call it writes new values into EAX, ECX and EDX, which callees may change, so the tests also
// show which registers the bodies read after a call and what they return in them. The helpers' arithmetic is tested
// with the helpers; the comparison with the translation, which is game code, stays outside Git.
#include <doctest/doctest.h>
#include <billboard_group.h>
#include <game/recomp/cpu.h>

#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

namespace {
using game::recomp::Cpu;
using game::recomp::load32;
using game::recomp::store32;
using namespace native::billboard_group;

// Guest addresses of the fixture (hand-picked, inside the 3 MB buffer), and the original's own addresses.
constexpr uint32_t kGroup = 0x1000;
constexpr uint32_t kChildren = 0x2000;          // children 0x100 apart, each with its own vtable
constexpr uint32_t kChildVtables = 0x8000;      // 0x40 apart
constexpr uint32_t kModels = 0x10000;           // models 0x100 apart: +0 vtable, +0x0C record, +0x58 fade, +0x5C
constexpr uint32_t kModelVtable = 0x18000;      // +0x14 the draw
constexpr uint32_t kModelRecords = 0x19000;     // +0x54 the centre (four dwords)
constexpr uint32_t kModelTable = 0x1A000;       // the model pointers, indexed by the child's +0x60
constexpr uint32_t kTableHolder = 0x1B000;      // *(0x00257CEC); +0xC0 the model table
constexpr uint32_t kRendererObject = 0x1C000;   // *(0x00251D6C); +0 its vtable
constexpr uint32_t kRendererVtable = 0x1D000;
constexpr uint32_t kRenderState = 0x00150800;   // the renderer's +0x128 (hand-picked targets)
constexpr uint32_t kSphereTest = 0x00153C50;    // +0x9C
constexpr uint32_t kModelDraw = 0x00047690;     // the model's +0x14
constexpr uint32_t kEntryEsp = 0x2F0000;
constexpr uint32_t kCallerReturn = 0x0BADCAFE;
constexpr uint32_t kRendererPointer = 0x00251D6C;
constexpr uint32_t kModelTablePointer = 0x00257CEC;
// The child methods' targets: child i's +0x30, +0x38 and +0x3C.
constexpr uint32_t method(uint32_t child, uint32_t offset) { return 0x00600000 + child * 0x100 + offset; }

uint32_t bits(float f) {
    uint32_t b;
    std::memcpy(&b, &f, 4);
    return b;
}
float as_float(uint32_t b) {
    float f;
    std::memcpy(&f, &b, 4);
    return f;
}

enum class Kind { Direct, Indirect };
struct Event {
    Kind kind;
    uint32_t target;
    uint32_t ret;          // the return address on the stack at the call
    uint32_t eax, ecx, edx, esp;
    uint32_t stack[3];     // the dwords above the return address
};
std::vector<Event> g_events;

// What the fake callees do.
struct Behaviour {
    float offset[3] = {0, 0, 0};       // transform_point: out = in + offset
    uint32_t sphere = 1;               // the sphere test's EAX
    bool sphere_writes_depth = false;  // and, if set, it writes `written_depth` to the child's +0x48 (ESI)
    uint32_t written_depth = 0;
    bool real_level = true;            // 0x000C29C0: the body, or `fixed_level` with RET 4
    uint32_t fixed_level = 0;
    bool real_child = false;           // 0x000C2FE0 through a child's +0x30: the body, or a plain RET
};
Behaviour g_behaviour;
uint32_t g_clobber = 0;

Event record(Kind kind, uint32_t target, const Cpu& c) {
    Event e{kind, target, load32(c.esp), c.eax, c.ecx, c.edx, c.esp, {}};
    for (uint32_t i = 0; i < 3; ++i) e.stack[i] = load32(c.esp + 4 + 4 * i);
    return e;
}
// What a callee may leave in the scratch registers: new values after every call.
void clobber(Cpu& c) {
    ++g_clobber;
    c.eax = 0xA0000000u | g_clobber;
    c.ecx = 0xC0000000u | g_clobber;
    c.edx = 0xD0000000u | g_clobber;
}

// The bodies call it with the return address pushed. helper<> gets the body's registers, which it writes to the Cpu,
// runs the Cpu fake on and reads back, as the generic bridge's view of a helper call.
struct FakeCalls {
    template <uint32_t Target, class Registers>
    static void helper(Registers& r, Cpu& c) {
        c.eax = r.eax; c.ecx = r.ecx; c.edx = r.edx; c.ebx = r.ebx; c.esp = r.esp; c.ebp = r.ebp; c.esi = r.esi;
        c.edi = r.edi;
        call<Target>(c);
        r.eax = c.eax; r.ecx = c.ecx; r.edx = c.edx; r.ebx = c.ebx; r.esp = c.esp; r.ebp = c.ebp; r.esi = c.esi;
        r.edi = c.edi;
    }
    template <uint32_t Target>
    static void call(Cpu& c) {
        if (Target == kLevel && g_behaviour.real_level) {
            level<FakeCalls>(c);
            return;
        }
        g_events.push_back(record(Kind::Direct, Target, c));
        if (Target == 0x001BAB20) {
            // transform_point(ECX out, EDX in): three floats.
            float in[3];
            for (uint32_t i = 0; i < 3; ++i) in[i] = as_float(load32(c.edx + 4 * i));
            for (uint32_t i = 0; i < 3; ++i) store32(c.ecx + 4 * i, bits(in[i] + g_behaviour.offset[i]));
        }
        const uint32_t level_result = g_behaviour.fixed_level;
        clobber(c);
        if (Target == 0x0014C7F0) {
            // math::absolute: FLD [ESP+4]; FABS; RET, the argument left to the caller.
            c.st0 = std::fabs(double(as_float(load32(c.esp + 4))));
            c.returns_float = 1;
        }
        if (Target == kLevel) {
            c.eax = level_result;
            c.esp += 8;   // RET 4
            return;
        }
        c.esp += 4;
    }
    static void indirect(Cpu& c, uint32_t target) {
        if (target == kDrawChild && g_behaviour.real_child) {
            draw_child<FakeCalls>(c);
            return;
        }
        g_events.push_back(record(Kind::Indirect, target, c));
        const uint32_t esi = c.esi;
        clobber(c);
        if (target == kRenderState) {
            c.esp += 16;   // stdcall: this and two values
        } else if (target == kSphereTest) {
            c.eax = g_behaviour.sphere;
            if (g_behaviour.sphere_writes_depth) store32(esi + 0x48, g_behaviour.written_depth);
            c.esp += 12;   // stdcall: this and the centre
        } else if (target == kModelDraw) {
            c.esp += 12;   // thiscall: two values
        } else {
            c.esp += 4;    // a child's method: thiscall, nothing on the stack
        }
    }
};

// A fresh 3 MB guest memory, the renderer and the model table.
struct Scene {
    std::vector<uint8_t> memory = std::vector<uint8_t>(0x300000, 0xA5);
    uintptr_t previous_base = xmem::base();
    Scene() {
        xmem::set_base(reinterpret_cast<uintptr_t>(memory.data()));
        g_events.clear();
        g_behaviour = Behaviour{};
        g_clobber = 0;
        store32(kRendererPointer, kRendererObject);
        store32(kRendererObject, kRendererVtable);
        store32(kRendererVtable + 0x128, kRenderState);
        store32(kRendererVtable + 0x9C, kSphereTest);
        store32(kModelTablePointer, kTableHolder);
        store32(kTableHolder + 0xC0, kModelTable);
        // The original's float constants (.rdata).
        store32(0x001CCA24, bits(50.0f));
        store32(0x001CA43C, bits(400.0f));
        store32(0x001C4BA4, bits(15.0f));
        store32(0x001CA438, bits(300.0f));
        store32(0x001CA434, bits(0.01f));
        store32(kEntryEsp, kCallerReturn);
    }
    ~Scene() { xmem::set_base(previous_base); }
    static uint32_t child(uint32_t i) { return kChildren + i * 0x100; }
    static uint32_t model(uint32_t i) { return kModels + i * 0x100; }
    // Child i: its vtable, flags (+0x30), depth (+0x48), level (+0x4C), model index (+0x60) and next (+0xC8).
    static uint32_t add_child(uint32_t i, uint32_t flags, uint32_t level, uint32_t depth_bits, uint32_t next) {
        const uint32_t ch = child(i), vtable = kChildVtables + i * 0x40;
        store32(ch, vtable);
        for (uint32_t offset : {0x30u, 0x38u, 0x3Cu}) store32(vtable + offset, method(i, offset));
        store32(ch + 0x30, flags);
        store32(ch + 0x48, depth_bits);
        store32(ch + 0x4C, level);
        store32(ch + 0x60, i);
        store32(ch + 0xC8, next);
        return ch;
    }
    // Model i with its record's centre.
    static uint32_t add_model(uint32_t i, float x, float y, float z, uint32_t w) {
        const uint32_t m = model(i), record = kModelRecords + i * 0x100;
        store32(kModelTable + 4 * i, m);
        store32(m, kModelVtable);
        store32(kModelVtable + 0x14, kModelDraw);
        store32(m + 0xC, record);
        store32(record + 0x54, bits(x));
        store32(record + 0x58, bits(y));
        store32(record + 0x5C, bits(z));
        store32(record + 0x60, w);
        return m;
    }
    static Cpu entry(uint32_t ecx, uint32_t argument) {
        store32(kEntryEsp + 4, argument);
        Cpu c{};
        c.eax = 0x11111111;
        c.ecx = ecx;
        c.edx = 0x33333333;
        c.ebx = 0x44444444;
        c.ebp = 0x55555555;
        c.esi = 0x66666666;
        c.edi = 0x77777777;
        c.esp = kEntryEsp;
        c.returns_float = 1;
        c.x87_status = 0x4100;   // C3 and C0 from an earlier comparison; no sticky flag
        return c;
    }
};

void check_call(const Event& e, Kind kind, uint32_t target, uint32_t ret, uint32_t esp) {
    CHECK(e.kind == kind);
    CHECK(e.target == target);
    CHECK(e.ret == ret);
    CHECK(e.esp == esp);
}

// The callee-saved registers as the entry had them, and the return.
void check_return(const Cpu& c, const Cpu& before, uint32_t popped) {
    CHECK(c.esp == before.esp + 4 + popped);
    CHECK(c.ebx == before.ebx);
    CHECK(c.ebp == before.ebp);
    CHECK(c.esi == before.esi);
    CHECK(c.edi == before.edi);
    CHECK(c.returns_float == 0);
}
}  // namespace

TEST_CASE("billboard group: an argument of 7 stores 20.0 at +0x10 and returns") {
    Scene s;
    Cpu c = Scene::entry(kGroup, 7);
    const Cpu before = c;
    store32(kGroup + 0x44, Scene::add_child(0, 0, 2, bits(1.0f), 0));
    draw_group<FakeCalls>(c);
    CHECK(g_events.empty());
    CHECK(load32(kGroup + 0x10) == 0x41A00000u);   // 20.0f
    check_return(c, before, 4);
    CHECK(c.eax == before.eax);
    CHECK(c.ecx == kGroup);   // MOV EDI, ECX leaves ECX
    CHECK(c.edx == before.edx);
    CHECK(load32(kEntryEsp - 4) == before.ebp);
    CHECK(load32(kEntryEsp - 8) == before.edi);
}

TEST_CASE("billboard group: three passes over the children, with the render-state calls between them") {
    Scene s;
    // Child: flags, level, depth. 0x200 is outside the byte TEST [ESI+0x30], BL reads; 0x1C0001 is a NaN.
    struct Spec { uint32_t flags, level, depth; bool second, third; };
    const std::array<Spec, 9> specs = {{
        {0x000, 2, bits(10.0f), true, true},
        {0x002, 2, bits(10.0f), false, false},       // hidden
        {0x000, 3, bits(10.0f), false, false},       // another level
        {0x000, 2, bits(50.0f), true, true},         // the limit itself: on (JP not taken on equal)
        {0x000, 2, 0x42480001u, true, false},        // the next float above 50.0
        {0x000, 2, 0x7FC00001u, true, false},        // NaN: unordered sets C0 and C3, so JP skips it
        {0x200, 2, 0x00000001u, true, true},         // a denormal depth, and a flag outside the byte
        {0x001, 2, bits(-60.0f), true, true},        // bit 0 is not BL's bit
        {0x0FD, 0, bits(10.0f), false, false},       // level 0
    }};
    for (uint32_t i = 0; i < specs.size(); ++i)
        Scene::add_child(i, specs[i].flags, specs[i].level, specs[i].depth,
                         i + 1 < specs.size() ? Scene::child(i + 1) : 0);
    store32(kGroup + 0x44, Scene::child(0));
    Cpu c = Scene::entry(kGroup, 0);
    const Cpu before = c;
    draw_group<FakeCalls>(c);

    // The frame: EBP, EDI, EBX, ESI pushed below the return address; each call's return address below them.
    const uint32_t frame = kEntryEsp - 16;
    size_t at = 0;
    for (uint32_t i = 0; i < specs.size(); ++i) {
        CAPTURE(i);
        REQUIRE(g_events.size() >= at + 3);
        check_call(g_events[at], Kind::Direct, 0x001BA9C0, 0x000C3A86, frame - 4);
        check_call(g_events[at + 1], Kind::Indirect, method(i, 0x30), 0x000C3A8D, frame - 4);
        CHECK(g_events[at + 1].ecx == Scene::child(i));
        check_call(g_events[at + 2], Kind::Direct, 0x001BAA50, 0x000C3A92, frame - 4);
        at += 3;
    }
    REQUIRE(g_events.size() > at);
    check_call(g_events[at], Kind::Indirect, kRenderState, 0x000C3AB4, frame - 16);
    CHECK(g_events[at].stack[0] == kRendererObject);
    CHECK(g_events[at].stack[1] == 0x306);
    CHECK(g_events[at].stack[2] == 0);
    CHECK(g_events[at].ecx == kRendererVtable);
    ++at;
    for (uint32_t i = 0; i < specs.size(); ++i) {
        if (!specs[i].second) continue;
        CAPTURE(i);
        REQUIRE(g_events.size() >= at + 3);
        check_call(g_events[at], Kind::Direct, 0x001BA9C0, 0x000C3ACF, frame - 4);
        check_call(g_events[at + 1], Kind::Indirect, method(i, 0x38), 0x000C3AD6, frame - 4);
        CHECK(g_events[at + 1].ecx == Scene::child(i));
        CHECK(g_events[at + 1].edx == kChildVtables + i * 0x40);
        check_call(g_events[at + 2], Kind::Direct, 0x001BAA50, 0x000C3ADB, frame - 4);
        at += 3;
    }
    REQUIRE(g_events.size() > at);
    check_call(g_events[at], Kind::Indirect, kRenderState, 0x000C3AFD, frame - 16);
    CHECK(g_events[at].stack[0] == kRendererObject);
    CHECK(g_events[at].stack[1] == 0x302);
    CHECK(g_events[at].stack[2] == 0x303);
    ++at;
    for (uint32_t i = 0; i < specs.size(); ++i) {
        if (!specs[i].third) continue;
        CAPTURE(i);
        REQUIRE(g_events.size() >= at + 3);
        check_call(g_events[at], Kind::Direct, 0x001BA9C0, 0x000C3B23, frame - 4);
        check_call(g_events[at + 1], Kind::Indirect, method(i, 0x3C), 0x000C3B2A, frame - 4);
        CHECK(g_events[at + 1].ecx == Scene::child(i));
        check_call(g_events[at + 2], Kind::Direct, 0x001BAA50, 0x000C3B2F, frame - 4);
        at += 3;
    }
    CHECK(g_events.size() == at);
    check_return(c, before, 4);
    // The last child's third-pass test: it is level 0, so EAX, ECX and EDX are the last pop's.
    CHECK(c.eax == (0xA0000000u | g_clobber));
    CHECK(c.ecx == (0xC0000000u | g_clobber));
    CHECK(c.edx == (0xD0000000u | g_clobber));
    // FLD of the denormal depth set DE; nothing else changed the sticky flags or the entry's condition bits.
    CHECK(c.x87_status == (0x4100 | 0x0002));
    CHECK(load32(frame) == before.esi);
    CHECK(load32(frame + 4) == before.ebx);
    CHECK(load32(frame + 8) == before.edi);
    CHECK(load32(frame + 12) == before.ebp);
}

TEST_CASE("billboard group: FNSTSW AX leaves the comparison's status word in AX") {
    // One child at level 2, too deep for the third pass (60.0), and one with a NaN depth: their comparison's status
    // word stays in AX: C3 C2 C0 (0x4500 when unordered, 0 when greater), TOP 0 with the stack empty, the sticky flags
    // and PE (0x20), over the high word the render-state call left in EAX.
    for (uint32_t depth : {bits(60.0f), 0xFFC00000u}) {
        CAPTURE(depth);
        Scene s;
        Scene::add_child(0, 0, 2, depth, 0);
        store32(kGroup + 0x44, Scene::child(0));
        Cpu c = Scene::entry(kGroup, 3);
        c.x87_status = 0x4110;   // UE already set
        draw_group<FakeCalls>(c);
        REQUIRE(g_events.size() == 3 + 1 + 3 + 1);
        const uint32_t render_state_clobber = 8;   // the eighth call: the second render-state call
        const uint32_t conditions = depth == bits(60.0f) ? 0x0000u : 0x4500u;
        CHECK(c.eax == (((0xA0000000u | render_state_clobber) & 0xFFFF0000u) | conditions | 0x10u | 0x20u));
        CHECK(c.ecx == (0xC0000000u | render_state_clobber));
        CHECK(c.x87_status == 0x4110);
    }
}

TEST_CASE("billboard group: an empty group makes only the two render-state calls") {
    Scene s;
    store32(kGroup + 0x44, 0);
    Cpu c = Scene::entry(kGroup, 0);
    const Cpu before = c;
    draw_group<FakeCalls>(c);
    REQUIRE(g_events.size() == 2);
    CHECK(g_events[0].target == kRenderState);
    CHECK(g_events[1].target == kRenderState);
    check_return(c, before, 4);
    CHECK(c.eax == 0xA0000002u);
}

TEST_CASE("billboard child: levels 0 and 1 and a hidden child draw nothing") {
    struct Case { uint32_t level, flags; bool pushes_edi; };
    for (const Case& k : {Case{0, 0, false}, Case{1, 0, true}, Case{2, 2, false}, Case{3, 0x102, false}}) {
        CAPTURE(k.level);
        CAPTURE(k.flags);
        Scene s;
        g_behaviour.real_level = false;
        g_behaviour.fixed_level = k.level;
        const uint32_t ch = Scene::add_child(5, k.flags, 0xEEEE, bits(1.0f), 0);
        const uint32_t m = Scene::add_model(5, 0, 0, 0, 0);
        Cpu c = Scene::entry(ch, 0x12345678);
        const Cpu before = c;
        draw_child<FakeCalls>(c);
        REQUIRE(g_events.size() == 2);
        check_call(g_events[0], Kind::Direct, 0x001BAAA0, 0x000C2FEB, kEntryEsp - 8);
        CHECK(g_events[0].ecx == ch + 4);
        check_call(g_events[1], Kind::Direct, kLevel, 0x000C3005, kEntryEsp - 12);
        CHECK(g_events[1].ecx == ch);
        CHECK(g_events[1].stack[0] == m);   // the model, from the table at *(0x00257CEC) + 0xC0
        CHECK(g_events[1].eax == m);
        CHECK(load32(ch + 0x4C) == k.level);
        check_return(c, before, 0);
        CHECK(c.eax == k.level);
        CHECK(c.ecx == 0xC0000002u);
        CHECK(c.edx == 0xD0000002u);
        CHECK(load32(kEntryEsp - 4) == before.esi);
        // PUSH EDI comes after the level and hidden tests, over the model argument's slot.
        CHECK(load32(kEntryEsp - 8) == (k.pushes_edi ? before.edi : m));
    }
}

TEST_CASE("billboard child: level 2 draws the model at 1.0, level 3 fades it by its depth") {
    struct Case { uint32_t level, depth, fade; };
    // (400.0 - depth) * 0.01f, rounded once to a float: 0.5, about 0.005, 1.0 and 0.67.
    for (const Case& k : {Case{2, bits(350.0f), 0x3F800000u}, Case{3, bits(350.0f), 0x3F000000u},
                          Case{3, bits(399.5f), 0x3BA3D70Au}, Case{3, bits(300.0f), 0x3F800000u},
                          Case{3, bits(333.0f), 0x3F2B851Eu}}) {
        CAPTURE(k.level);
        CAPTURE(k.depth);
        Scene s;
        g_behaviour.real_level = false;
        g_behaviour.fixed_level = k.level;
        const uint32_t ch = Scene::add_child(3, 0x1, 0, k.depth, 0);
        store32(ch + 0x40, 0xFFFF9000u);   // the angle; plus 0x8000 wraps to 0x00001000
        store32(ch + 0x6C, 0xCAFEF00Du);
        store32(ch + 0x7C, 0x7C7C7C7Cu);
        store32(ch + 0x80, 0x80808080u);
        const uint32_t m = Scene::add_model(3, 0, 0, 0, 0);
        Cpu c = Scene::entry(ch, 0);
        const Cpu before = c;
        draw_child<FakeCalls>(c);
        REQUIRE(g_events.size() == 4);
        const uint32_t rotate_return = k.level == 3 ? 0x000C3040 : 0x000C3091;
        const uint32_t draw_return = k.level == 3 ? 0x000C306A : 0x000C30B0;
        check_call(g_events[2], Kind::Direct, 0x001BB330, rotate_return, kEntryEsp - 12);
        CHECK(g_events[2].ecx == 0x00001000u);
        check_call(g_events[3], Kind::Indirect, kModelDraw, draw_return, kEntryEsp - 20);
        CHECK(g_events[3].ecx == m);
        CHECK(g_events[3].stack[0] == 0x7C7C7C7Cu);
        CHECK(g_events[3].stack[1] == 0x80808080u);
        CHECK(load32(m + 0x5C) == 0xCAFEF00Du);
        CHECK(load32(m + 0x58) == k.fade);
        CHECK(load32(ch + 0x4C) == k.level);
        check_return(c, before, 0);
        CHECK(c.eax == 0xA0000004u);   // what the model's draw left
        CHECK(load32(kEntryEsp - 8) == before.edi);
        CHECK(c.x87_status == 0x4100);
    }
}

TEST_CASE("billboard level: the centre's depth, the flags and the level by distance") {
    // z: the model's centre; dz: what transform_point adds to it (the depth is the transformed point's).
    struct Case { float z, dz; uint32_t sphere; uint32_t level; bool tested; };
    const Case cases[] = {
        {-400.0f, 0, 1, 0, false},       // the far limit itself: off (JP taken on equal)
        {399.99997f, 0, 0, 0, true},     // inside, but outside the sphere test
        {399.99997f, 0, 1, 3, true},
        {300.0f, 0, 1, 3, true},         // level 3 from 300.0
        {-299.99997f, 0, 1, 2, true},
        {15.000001f, 0, 1, 2, true},
        {-15.0f, 0, 1, 1, true},         // level 1 up to 15.0, included
        {0.0f, 0, 1, 1, true},
        {-350.0f, 100.0f, 1, 2, true},   // the transformed point decides: -250
        {std::nanf(""), 0, 1, 0, false},  // unordered: off before the sphere test
    };
    for (const Case& k : cases) {
        for (uint32_t flags : {0x00000001u, 0x00000010u, 0x00000011u, 0xFFFFFFEEu}) {
            CAPTURE(k.z);
            CAPTURE(flags);
            Scene s;
            g_behaviour.sphere = k.sphere;
            g_behaviour.offset[0] = 1.0f;
            g_behaviour.offset[2] = k.dz;
            const uint32_t ch = Scene::add_child(1, flags, 0, 0, 0);
            const uint32_t m = Scene::add_model(1, 2.5f, -3.5f, k.z, 0xDEADBEEF);
            Cpu c = Scene::entry(ch, m);
            const Cpu before = c;
            level<FakeCalls>(c);
            const float z = k.z + k.dz;
            // E-0x10 .. E-1: the local centre; E-0x14 ESI; E-0x18 EDI; E-0x1C the absolute's argument, then the
            // sphere test's centre.
            const uint32_t local = kEntryEsp - 0x10;
            REQUIRE(g_events.size() == (k.tested ? 3u : 2u));
            check_call(g_events[0], Kind::Direct, 0x001BAB20, 0x000C29FB, kEntryEsp - 0x1C);
            CHECK(g_events[0].ecx == local);
            CHECK(g_events[0].edx == local);
            CHECK(g_events[0].stack[0] == before.edi);   // [ESP+4] is the saved EDI
            check_call(g_events[1], Kind::Direct, 0x0014C7F0, 0x000C2A05, kEntryEsp - 0x20);
            CHECK(g_events[1].stack[0] == bits(z));
            if (k.tested) {
                check_call(g_events[2], Kind::Indirect, kSphereTest, 0x000C2A3B, kEntryEsp - 0x24);
                CHECK(g_events[2].stack[0] == kRendererObject);
                CHECK(g_events[2].stack[1] == local);
                CHECK(g_events[2].edx == kRendererVtable);
            }
            CHECK(c.eax == k.level);
            check_return(c, before, 4);
            // The depth, |z|, as a float.
            CHECK(load32(ch + 0x48) == bits(std::fabs(z)));
            // Bit 4 clear: set it and clear bit 0; then bit 0 is set once the sphere test passes.
            uint32_t expected = flags;
            if ((expected & 0x10) == 0) expected = (expected & ~1u) | 0x10;
            if (k.tested && k.sphere) expected |= 1;
            CHECK(load32(ch + 0x30) == expected);
            // The frame's stale bytes: the transformed centre (its fourth dword copied), ESI, EDI, then z or the
            // sphere test's arguments.
            CHECK(load32(local) == bits(3.5f));
            CHECK(load32(local + 4) == bits(-3.5f));
            CHECK(load32(local + 8) == bits(z));
            CHECK(load32(local + 12) == 0xDEADBEEFu);
            CHECK(load32(kEntryEsp - 0x14) == before.esi);
            CHECK(load32(kEntryEsp - 0x18) == before.edi);
            CHECK(load32(kEntryEsp - 0x1C) == (k.tested ? local : bits(z)));
        }
    }
}

TEST_CASE("billboard level: the sphere test may move the depth the level reads") {
    // The levels after the sphere test read the depth from +0x48 again (0x000C2A3F, 0x000C2A65).
    struct Case { uint32_t written; uint32_t level; };
    for (const Case& k : {Case{bits(10.0f), 1}, Case{bits(100.0f), 2}, Case{bits(1000.0f), 3},
                          Case{0x7FC00000u, 3}}) {
        CAPTURE(k.written);
        Scene s;
        g_behaviour.sphere_writes_depth = true;
        g_behaviour.written_depth = k.written;
        const uint32_t ch = Scene::add_child(2, 0, 0, 0, 0);
        const uint32_t m = Scene::add_model(2, 0, 0, 350.0f, 0);
        Cpu c = Scene::entry(ch, m);
        level<FakeCalls>(c);
        CHECK(c.eax == k.level);
        CHECK(load32(ch + 0x48) == k.written);
    }
}

TEST_CASE("billboard level: denormal depths set DE when read from memory, and their exact store sets no UE") {
    Scene s;
    const uint32_t ch = Scene::add_child(4, 0, 0, 0, 0);
    const uint32_t m = Scene::add_model(4, 0, 0, as_float(0x80000003u), 0);   // a negative denormal z
    Cpu c = Scene::entry(ch, m);
    c.x87_status = 0;
    level<FakeCalls>(c);
    CHECK(c.eax == 1);
    CHECK(load32(ch + 0x48) == 0x00000003u);
    // FST of a denormal that is exact sets no UE; FLD of it from +0x48 sets DE.
    CHECK(c.x87_status == 0x0002);
}

TEST_CASE("billboard child: through the level body, as the installed group runs it") {
    // 0x000C2FE0 with the real 0x000C29C0 body under it: a child at depth 350 draws at fade 0.5.
    Scene s;
    const uint32_t ch = Scene::add_child(6, 0, 0, 0, 0);
    const uint32_t m = Scene::add_model(6, 1.0f, 2.0f, -350.0f, 0);
    Cpu c = Scene::entry(ch, 0);
    const Cpu before = c;
    draw_child<FakeCalls>(c);
    REQUIRE(g_events.size() == 6);
    CHECK(g_events[0].target == 0x001BAAA0);
    CHECK(g_events[1].target == 0x001BAB20);
    CHECK(g_events[1].esp == kEntryEsp - 12 - 0x1C);   // level's frame below its return address at E-12
    CHECK(g_events[2].target == 0x0014C7F0);
    CHECK(g_events[3].target == kSphereTest);
    CHECK(g_events[4].target == 0x001BB330);
    CHECK(g_events[5].target == kModelDraw);
    CHECK(load32(ch + 0x48) == bits(350.0f));
    CHECK(load32(ch + 0x4C) == 3);
    CHECK(load32(m + 0x58) == 0x3F000000u);
    check_return(c, before, 0);
}

TEST_CASE("billboard group: the children's +0x30 method through the child body") {
    // The whole group with 0x000C2FE0 and 0x000C29C0 run as bodies: per child the matrix push, translate_by,
    // transform_point, absolute, the sphere test when nearer than 400.0, the rotation and the draw when visible at
    // level 2 or 3, and the pop.
    Scene s;
    g_behaviour.real_child = true;
    const float zs[] = {-500.0f, -100.0f, -350.0f, -5.0f};
    for (uint32_t i = 0; i < 4; ++i) {
        Scene::add_child(i, 0, 0, 0, i + 1 < 4 ? Scene::child(i + 1) : 0);
        store32(kChildVtables + i * 0x40 + 0x30, kDrawChild);
        Scene::add_model(i, 0, 0, zs[i], 0);
    }
    store32(kGroup + 0x44, Scene::child(0));
    Cpu c = Scene::entry(kGroup, 0);
    const Cpu before = c;
    draw_group<FakeCalls>(c);
    const uint32_t expected_levels[] = {0, 2, 3, 1};
    for (uint32_t i = 0; i < 4; ++i) CHECK(load32(Scene::child(i) + 0x4C) == expected_levels[i]);
    std::vector<uint32_t> targets;
    for (const Event& e : g_events) targets.push_back(e.target);
    const std::vector<uint32_t> expected = {
        // child 0, beyond 400: no sphere test
        0x001BA9C0, 0x001BAAA0, 0x001BAB20, 0x0014C7F0, 0x001BAA50,
        // child 1, level 2: drawn at 1.0
        0x001BA9C0, 0x001BAAA0, 0x001BAB20, 0x0014C7F0, kSphereTest, 0x001BB330, kModelDraw, 0x001BAA50,
        // child 2, level 3: drawn faded
        0x001BA9C0, 0x001BAAA0, 0x001BAB20, 0x0014C7F0, kSphereTest, 0x001BB330, kModelDraw, 0x001BAA50,
        // child 3, level 1: not drawn
        0x001BA9C0, 0x001BAAA0, 0x001BAB20, 0x0014C7F0, kSphereTest, 0x001BAA50,
        kRenderState,
        // the second pass: child 1 (level 2)
        0x001BA9C0, method(1, 0x38), 0x001BAA50,
        kRenderState,
        // the third pass: child 1 is at 100.0, beyond 50.0
    };
    CHECK(targets == expected);
    check_return(c, before, 4);
}
