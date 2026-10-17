// The recompiled code's dispatch table (game/recomp/runtime.h): the lookups an indirect call, an override and the
// RET n check make by guest address. set_dispatch builds a page index over the sorted table, so a lookup is one index
// load and a short scan rather than a binary search over the whole table (M16 survey item 5); these tests check the
// index finds exactly what a search of the table finds, for every address around the entries, and stays bounded.
#include <doctest/doctest.h>

#include <cstdint>
#include <stdexcept>
#include <string>
#include <vector>

#include "game/kernel.h"
#include "game/recomp/runtime.h"

namespace rc = game::recomp;

namespace {

void first_function(rc::Cpu&) {}
void second_function(rc::Cpu&) {}
void override_function(rc::Cpu&) {}

// Puts back the table that was registered before the test (the fixtures' translation, or none), and a kernel table
// whose fatal service throws, so a test can see set_dispatch stop (game::unreachable, spec M11-D4).
struct DispatchScope {
    size_t saved_count = 0;
    const rc::DispatchEntry* saved = rc::dispatch_entries(&saved_count);
    const char* saved_sha1 = rc::translation_xbe_sha1();   // the registrant's string, which outlives the test
    game::kernel::Services services{};

    DispatchScope() {
        services.fatal = [](const char* message) { throw std::runtime_error(message); };
        game::kernel::set_services(&services);
    }
    ~DispatchScope() {
        game::kernel::set_services(nullptr);
        rc::set_dispatch(saved, saved_count, saved_sha1);
    }
};

// A table built from addresses (sorted by the caller): each entry's ret_bytes is its index, so a lookup's result says
// which entry it found, and its slot alternates between null and a slot of its own.
struct Table {
    std::vector<rc::DispatchEntry> entries;
    std::vector<rc::Function> slots;

    explicit Table(const std::vector<uint32_t>& addresses) : slots(addresses.size()) {
        for (size_t i = 0; i < addresses.size(); ++i) {
            const rc::Function function = (i % 3 == 0) ? &first_function : &second_function;
            slots[i] = function;
            rc::Function* slot = (i % 2 == 0) ? &slots[i] : nullptr;
            entries.push_back({addresses[i], function, rc::kEntryFunctionStart, slot, uint32_t(i)});
        }
    }
    void install() const { rc::set_dispatch(entries.data(), entries.size(), "dispatch test table"); }
    // What a search of the whole table finds at `address`: the entry's index, or -1.
    int64_t search(uint32_t address) const {
        for (size_t i = 0; i < entries.size(); ++i)
            if (entries[i].address == address) return int64_t(i);
        return -1;
    }
};

// Every lookup at `address` agrees with a search of the table.
void check_address(const Table& table, uint32_t address) {
    const int64_t i = table.search(address);
    if (i < 0) {
        CHECK(rc::find_function(address) == nullptr);
        CHECK(rc::original_ret_bytes(address) == rc::kRetUnknown);
        return;
    }
    CHECK(rc::find_function(address) == table.entries[size_t(i)].function);
    CHECK(rc::original_ret_bytes(address) == uint32_t(i));
}

// The shapes the game's table has: entries a byte apart (entry points inside one function), a run of entries in one
// 256-byte page, entries on page boundaries counted from the first entry, a long gap, and a last entry far away.
std::vector<uint32_t> game_like_addresses() {
    std::vector<uint32_t> a = {0x00011000, 0x00011001, 0x00011002, 0x000110FF, 0x00011100, 0x00011101};
    for (uint32_t x = 0x00011200; x < 0x00011300; x += 6) a.push_back(x);   // 43 entries in one page
    a.push_back(0x00011300);
    a.push_back(0x00011400);
    a.push_back(0x000114FF);
    a.push_back(0x00080000);   // a gap of many empty pages
    a.push_back(0x00080123);
    a.push_back(0x0018F7F0);
    return a;
}

}  // namespace

TEST_CASE("recomp dispatch: every address around the entries finds what a search of the table finds") {
    DispatchScope scope;
    const Table table(game_like_addresses());
    table.install();
    for (uint32_t address = 0x00010C00; address < 0x00011800; ++address) check_address(table, address);
    for (uint32_t address = 0x0007FE00; address < 0x00080400; ++address) check_address(table, address);
    for (uint32_t address = 0x0018F400; address < 0x0018FC00; ++address) check_address(table, address);
    for (uint32_t address : {0x00000000u, 0x0000FFFFu, 0x00040000u, 0x00190000u, 0x7FFFFFFFu, 0xFFFFFFFFu})
        check_address(table, address);
}

TEST_CASE("recomp dispatch: an entry without a slot runs its function, and takes no override") {
    DispatchScope scope;
    const Table table(game_like_addresses());
    table.install();
    // Entry 1 (0x00011001) has no slot, entry 2 (0x00011002) has one.
    CHECK(rc::find_function(0x00011001) == table.entries[1].function);
    CHECK_FALSE(rc::set_override(0x00011001, &override_function));
    CHECK(rc::find_function(0x00011001) == table.entries[1].function);

    REQUIRE(rc::set_override(0x00011002, &override_function));
    CHECK(rc::find_function(0x00011002) == &override_function);
    REQUIRE(rc::set_override(0x00011002, nullptr));
    CHECK(rc::find_function(0x00011002) == table.entries[2].function);
    CHECK_FALSE(rc::set_override(0x00011003, &override_function));   // no entry there
}

TEST_CASE("recomp dispatch: replacing the table replaces the index") {
    DispatchScope scope;
    const Table first(game_like_addresses());
    const Table second({0x00020000, 0x00020010, 0x00150000});
    first.install();
    CHECK(rc::find_function(0x00011000) != nullptr);
    CHECK(rc::find_function(0x00020010) == nullptr);

    second.install();
    CHECK(rc::find_function(0x00011000) == nullptr);   // the first table's entries are gone
    CHECK(rc::find_function(0x0018F7F0) == nullptr);
    for (uint32_t address = 0x0001FF00; address < 0x00020100; ++address) check_address(second, address);
    check_address(second, 0x00150000);

    rc::set_dispatch(nullptr, 0, "");
    CHECK(rc::dispatch_index_bytes() == 0u);
    for (uint32_t address : {0x00000000u, 0x00011000u, 0x00020000u, 0xFFFFFFFFu})
        CHECK(rc::find_function(address) == nullptr);
    CHECK_FALSE(rc::set_override(0x00020000, &override_function));
    CHECK(rc::original_ret_bytes(0x00020000) == rc::kRetUnknown);
}

TEST_CASE("recomp dispatch: the index stays small whatever the table's span") {
    DispatchScope scope;
    // A span like the game's (0x00011000-0x0018F7F0): 256-byte pages, 4 bytes each, plus the end mark.
    const Table game(game_like_addresses());
    game.install();
    const size_t game_pages = ((0x0018F7F0 - 0x00011000) >> 8) + 1;
    CHECK(rc::dispatch_index_bytes() == (game_pages + 1) * sizeof(uint32_t));
    CHECK(rc::dispatch_index_bytes() <= 32u * 1024u);

    // The widest span there is: the pages grow so that the index never passes 16,384 pages (64 KiB).
    const Table widest({0x00000000, 0x00001000, 0xFFFC0000, 0xFFFFFFFF});
    widest.install();
    CHECK(rc::dispatch_index_bytes() <= (16384u + 1u) * sizeof(uint32_t));
    for (uint32_t address : {0x00000000u, 0x00000001u, 0x00001000u, 0x00001001u, 0xFFFBFFFFu, 0xFFFC0000u,
                             0xFFFFFFFEu, 0xFFFFFFFFu})
        check_address(widest, address);

    // One entry: one page.
    const Table single({0x00123456});
    single.install();
    CHECK(rc::dispatch_index_bytes() == 2 * sizeof(uint32_t));
    check_address(single, 0x00123455);
    check_address(single, 0x00123456);
    check_address(single, 0x00123457);
}

TEST_CASE("recomp dispatch: a table out of order stops, and the table before it stays") {
    DispatchScope scope;
    const Table good({0x00011000, 0x00011100});
    good.install();
    const Table unsorted({0x00011100, 0x00011000});
    const Table duplicate({0x00011000, 0x00011000});
    for (const Table* bad : {&unsorted, &duplicate}) {
        std::string message = "(no stop)";
        try {
            bad->install();
        } catch (const std::runtime_error& e) {
            message = e.what();
        }
        CHECK(message.find("sorted") != std::string::npos);
        check_address(good, 0x00011000);   // the table that was registered keeps working
        check_address(good, 0x00011100);
        check_address(good, 0x00011050);
    }
}
