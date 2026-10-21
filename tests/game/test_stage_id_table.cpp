// The id table (game/src/stage/id_table.cpp): the lookup, the bounded setters, and the constructor and destructor over
// the CRT's heap (a process heap made on the fake kernel, as test_crt_malloc.cpp does).
#include <doctest/doctest.h>

#include <cstdint>

#include "crt/malloc.h"
#include "heap_fixture.h"
#include "stage/id_table.h"
#include "xapi/heap.h"

namespace st = game::stage;
namespace x = game::xapi;
using test_support::HeapFixture;

namespace {

constexpr xmem::GuestAddr kProcess = 0x00600000;
constexpr xmem::GuestAddr kParameters = 0x00230000;
constexpr xmem::GuestAddr kTable = 0x00300000;
constexpr xmem::GuestAddr kNodes = 0x00310000;

void make_process_heap(HeapFixture& f) {
    for (uint32_t i = 0; i < 0x30; i += 4) f.at<uint32_t>(kParameters + i) = 0;
    f.at<uint32_t>(kParameters) = 0x30;
    REQUIRE(x::create_heap(x::kHeapGrowable, 0, 0x100000, 0x1000, 0, kParameters) == kProcess);
    f.at<uint32_t>(x::kProcessHeap) = kProcess;
    f.kernel.calls.clear();
}

st::IdTable* table() {
    return xmem::host<st::IdTable>(kTable);
}

// A node at kNodes + n * 0x18 with `key` and `value`, appended to its bucket's chain.
void add_node(HeapFixture& f, uint32_t n, uint32_t key, uint32_t value) {
    const xmem::GuestAddr node = kNodes + n * st::kIdTableNodeBytes;
    f.at<uint32_t>(node) = key;
    f.at<uint32_t>(node + 8) = value;
    f.at<uint32_t>(node + 0x10) = 0;
    xmem::GuestAddr& head = table()->bucket_first[key & 0xFF];
    if (head == 0) {
        head = node;
    } else {
        xmem::GuestAddr last = head;
        while (f.at<uint32_t>(last + 0x10) != 0) last = f.at<uint32_t>(last + 0x10);
        f.at<uint32_t>(last + 0x10) = node;
    }
}

}  // namespace

TEST_CASE("id table: find_value follows the key's bucket chain and returns the node's value, -1 when absent") {
    HeapFixture f;
    add_node(f, 0, 0x0105, 11);
    add_node(f, 1, 0x0205, 22);   // the same bucket (low byte 5), after the first
    add_node(f, 2, 0x0007, 33);
    CHECK(st::find_value(table(), 0x0105) == 11);
    CHECK(st::find_value(table(), 0x0205) == 22);
    CHECK(st::find_value(table(), 0x0007) == 33);
    CHECK(st::find_value(table(), 0x0305) == 0xFFFFFFFFu);   // right bucket, no such key
    CHECK(st::find_value(table(), 0x0009) == 0xFFFFFFFFu);   // empty bucket
}

TEST_CASE("id table: the keys 0x100 and 0x101 stand for the selected entry of the two value stacks") {
    HeapFixture f;
    add_node(f, 0, 0x0042, 4242);
    add_node(f, 1, 0x00A7, 1717);
    for (uint32_t i = 0; i < 10; ++i) {
        table()->values_a[i] = 0xFFFFFFFFu;
        table()->values_b[i] = 0xFFFFFFFFu;
    }
    st::set_value_a(table(), 3, 0x42);
    st::set_value_b(table(), 7, 0xA7);
    CHECK(st::find_value(table(), 0x100) == 0xFFFFFFFFu);   // the selected entry (0) is -1: bucket 0xFF, nothing there
    st::select_a(table(), 3);
    st::select_b(table(), 7);
    CHECK(st::find_value(table(), 0x100) == 4242);
    CHECK(st::find_value(table(), 0x101) == 1717);
    CHECK(st::find_value(table(), 0x102) == 0xFFFFFFFFu);   // an ordinary key: not selected
}

TEST_CASE("id table: the setters ignore an index of 10 or more") {
    HeapFixture f;
    st::set_value_a(table(), 10, 5);
    st::set_value_b(table(), 0xFFFFFFFFu, 5);
    st::select_a(table(), 10);
    st::select_b(table(), 99);
    CHECK(table()->values_a[0] == 0);
    CHECK(table()->selector_a == 0);
    CHECK(table()->selector_b == 0);
    st::set_value_a(table(), 9, 0x1234);
    st::set_value_b(table(), 9, 0x5678);
    st::select_a(table(), 9);
    st::select_b(table(), 9);
    CHECK(table()->values_a[9] == 0x1234);
    CHECK(table()->values_b[9] == 0x5678);
    CHECK(table()->selector_a == 9);
    CHECK(table()->selector_b == 9);
}

TEST_CASE("id table: the constructor allocates the pool, links its nodes and empties the buckets") {
    HeapFixture f;
    make_process_heap(f);
    // Dirty memory, to see what the constructor writes.
    for (uint32_t i = 0; i < 0x1040; i += 4) f.at<uint32_t>(kTable + i) = 0xCCCCCCCCu;
    st::IdTable* t = st::construct_id_table(table());
    CHECK(t == table());
    CHECK(t->vtable == st::kIdTableVtable);
    const xmem::GuestAddr pool = t->pool;
    CHECK(pool != 0);
    CHECK(t->free_first == pool);
    CHECK(t->free_last == pool + 0x5FE8);
    CHECK(t->free_count == 0x400);
    // Node k's free_next is node k + 1; the last one ends the list.
    CHECK(f.at<uint32_t>(pool + 0x14) == pool + 0x18);
    CHECK(f.at<uint32_t>(pool + 0x18 + 0x14) == pool + 0x30);
    CHECK(f.at<uint32_t>(pool + 0x5FE8 - 0x18 + 0x14) == pool + 0x5FE8);
    CHECK(f.at<uint32_t>(pool + 0x5FE8 + 0x14) == 0);
    for (uint32_t b = 0; b < 256; ++b) {
        CHECK(t->bucket_first[b] == 0);
        CHECK(t->bucket_last_link[b] == kTable + 0x14 + b * 4);
    }
    for (uint32_t i = 0; i < st::kIdTableSlots; ++i) CHECK(t->slot_used[i] == 0);
    CHECK(t->selector_a == 0);
    CHECK(t->selector_b == 0);
    for (uint32_t i = 0; i < 10; ++i) {
        CHECK(t->values_a[i] == 0xFFFFFFFFu);
        CHECK(t->values_b[i] == 0xFFFFFFFFu);
    }
    CHECK(t->next_key == 0x10000);
    CHECK(f.at<uint32_t>(kTable + 0x1040) == 0);   // the constructor stops at +0x103C
}

TEST_CASE("id table: the destructor frees the pool, and the table too when bit 0 of the flags is set") {
    {
        HeapFixture f;
        make_process_heap(f);
        const xmem::GuestAddr whole = game::crt::malloc(0x1040);
        st::IdTable* t = st::construct_id_table(xmem::host<st::IdTable>(whole));
        const xmem::GuestAddr pool = t->pool;
        CHECK(pool == whole + 0x1050);   // allocated right after the table's block (16-byte blocks, 8 bytes of header)
        CHECK(st::destroy_id_table(t, 0) == t);
        CHECK(t->vtable == st::kIdTableVtable);
        CHECK(game::crt::malloc(0x6000) == pool);            // the pool was freed, and nothing else
        CHECK(game::crt::malloc(0x1040) != whole);           // the table's block is still in use
    }
    {
        HeapFixture f;
        make_process_heap(f);
        const xmem::GuestAddr whole = game::crt::malloc(0x1040);
        st::IdTable* t = st::construct_id_table(xmem::host<st::IdTable>(whole));
        CHECK(st::destroy_id_table(t, 3) == t);   // only bit 0 counts
        CHECK(game::crt::malloc(0x7000) == whole);           // both freed and joined
    }
}
