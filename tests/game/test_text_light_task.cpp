// The light's task methods (game/src/text/light_task.cpp): the constructor 0x0003E5F0, the destructor 0x0003E420 and
// the deleting destructor 0x0003E640; and the drawing object with a random phase (phased_draw_object.cpp, 0x0003D790).
#include <doctest/doctest.h>

#include <cstdint>
#include <cstring>

#include "draw/draw.h"
#include "guest_memory.h"
#include "task/task.h"
#include "task_fixture.h"
#include "text/text.h"
#include "text_fixture.h"
#include "text_task_fixture.h"

namespace tx = game::text;
using game::task::Task;
using test_support::float_bits;
using test_support::TaskFixture;
using test_support::TextTaskFixture;

TEST_CASE("text: construct_light constructs the task, then stores the vtable, the direction and the colour") {
    TaskFixture f;
    Task* parent = f.task(0);
    f.manager().first_root = xmem::GuestPtr<Task>::from(parent);
    tx::Light* light = &f.at<tx::Light>(TaskFixture::address(1));
    std::memset(&f.at<uint8_t>(TaskFixture::address(1)), 0xAA, sizeof(tx::Light));
    CHECK(tx::construct_light(light, parent, 0x55, 0x40000000u) == light);
    CHECK(light->task.vtable == tx::kLightVtable);
    CHECK(light->task.id == 0x55);
    CHECK(light->task.flags == 0x40000000u);
    CHECK(light->task.parent.address() == TaskFixture::address(0));
    CHECK(parent->first_child.address() == TaskFixture::address(1));
    CHECK(f.manager().tasks[0x55].address() == TaskFixture::address(1));
    CHECK(f.manager().task_count == 1u);
    CHECK(float_bits(light->direction.x) == 0xBED52546u);
    CHECK(float_bits(light->direction.y) == 0xBF384B5Eu);
    CHECK(float_bits(light->direction.z) == 0xBF222681u);
    CHECK(light->colour == 0x00FFFFFFu);
    CHECK(f.dword(TaskFixture::address(1) + 0x40) == 0xAAAAAAAAu);   // +0x40, +0x48 and +0x58.. are not written
    CHECK(f.dword(TaskFixture::address(1) + 0x48) == 0xAAAAAAAAu);
    CHECK(f.dword(TaskFixture::address(1) + 0x58) == 0xAAAAAAAAu);
    CHECK(f.dword(TaskFixture::address(1) + 0x64) == 0xAAAAAAAAu);
}

TEST_CASE("text: destroy_light stores the vtable and runs the task destructor, returning the manager") {
    TaskFixture f;
    Task* a = f.task(1);
    Task* b = f.task(2);
    f.link_siblings({a, b}, TaskFixture::address(0));
    f.task(0)->first_child = xmem::GuestPtr<Task>::from(a);
    f.manager().task_count = 2;
    tx::Light* light = reinterpret_cast<tx::Light*>(a);
    light->colour = 0x123;
    CHECK(tx::destroy_light(light) == TaskFixture::kManager);
    CHECK(a->vtable == game::task::kTaskVtable);   // the light's vtable, then the root class's
    CHECK(f.task(0)->first_child.address() == TaskFixture::address(2));
    CHECK(f.manager().task_count == 1u);
    CHECK(light->colour == 0x123u);
}

TEST_CASE("text: delete_light destroys, and frees the light only when bit 0 of the flags is set") {
    TextTaskFixture f;
    tx::Light* light = f.allocate<tx::Light>(sizeof(tx::Light), 0);
    const xmem::GuestAddr address = xmem::guest(light);
    CHECK(tx::delete_light(light, 0xFE) == light);
    CHECK(light->task.vtable == game::task::kTaskVtable);
    CHECK(f.manager().task_count == 0xFFFFFFFFu);
    CHECK_FALSE(f.reused_by_next_malloc(address, sizeof(tx::Light)));
    CHECK(tx::delete_light(light, 1) == light);
    CHECK(f.reused_by_next_malloc(address, sizeof(tx::Light)));
}

TEST_CASE("text: construct_phased_draw_object constructs the base, then its own fields and a random phase") {
    test_support::TextFixture f;
    constexpr xmem::GuestAddr kObject = 0x002E0000;
    f.at<uint32_t>(0x001CB0EC) = 0x38000000;   // 2^-15, the generator's scale
    f.at<uint32_t>(tx::kPhaseGenerator) = 0x1234;
    tx::PhasedDrawObject* o = &f.at<tx::PhasedDrawObject>(kObject);
    std::memset(&f.at<uint8_t>(kObject), 0xAA, sizeof(tx::PhasedDrawObject));
    CHECK(tx::construct_phased_draw_object(o) == o);
    CHECK(o->base.vtable == tx::kPhasedDrawObjectVtable);
    CHECK(o->base.flags == 0x209u);   // the base's 9, and bit 9
    CHECK(o->base.callback_slot40 == game::draw::kCallbackSlot40);
    CHECK(o->float_0x74 == 0x3F70A3D7u);
    CHECK(o->float_0x78 == 0x3F19999Au);
    CHECK(o->float_0x7C == 0x41A00000u);
    CHECK(o->float_0x80 == 0x3F800000u);
    CHECK(o->dword_0x84 == 0u);
    CHECK(o->dword_0x88 == 0u);
    CHECK(o->float_0x8C == 0xBF800000u);
    CHECK(f.dword(kObject + 0x90) == 0xAAAAAAAAu);   // not written
    CHECK(o->float_0x94 == 0x3F800000u);
    // The generator: (0x1234 * 0x8D + 0x3CB) & 0x7FFF = 0x0A6F, and the phase is that * 2^-15.
    CHECK(f.dword(tx::kPhaseGenerator) == 0x0A6Fu);
    CHECK(o->phase == float(0x0A6F) / 32768.0f);
    CHECK(o->dword_0x9C == 0u);
}
