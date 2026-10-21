// Chains of emitters (0x000606C0 and its siblings, the cdecl wrappers), on guest memory holding a manager task with emitter
// children linked by chain id, and the game's task manager.
#include <doctest/doctest.h>

#include <cmath>
#include <cstdint>
#include <cstring>

#include "model_fixture.h"

namespace md = game::model;
namespace tk = game::task;
using test_support::bits_of;

namespace {

// The chain 1 -> 2 -> 3, a loner 9, and a chain 5 -> 7 whose next (7) does not exist, in the manager's child list in this order.
struct ChainFixture : test_support::ModelFixture {
    ChainFixture() {
        add_chain_emitter(0, 1, 2, 10);
        add_chain_emitter(1, 9, 0, 11);
        add_chain_emitter(2, 2, 3, 10);
        add_chain_emitter(3, 3, 0, 12);
        add_chain_emitter(4, 5, 7, 10);
    }
    md::Emitter& e(uint32_t n) { return at<md::Emitter>(chain_emitter_address(n)); }
    bool killed(uint32_t n) { return (e(n).task.flags & tk::kFlagKilled) != 0; }
};

}  // namespace

TEST_CASE("model chain: the setters reach every emitter of the chain, in order, and stop where the chain does") {
    ChainFixture f;
    const game::Vector3 v = {1.0f, 2.0f, 3.0f};
    md::set_chain_position(&f.chain_manager(), 1, &v);
    for (uint32_t n : {0u, 2u, 3u}) {
        CAPTURE(n);
        CHECK(f.e(n).definition.position.x == 1.0f);
        CHECK(f.e(n).definition.position.z == 3.0f);
    }
    CHECK(f.e(1).definition.position.x == 0.0f);   // the loner is another chain
    CHECK(f.e(4).definition.position.x == 0.0f);
    // A chain whose next id names no emitter ends after its last emitter.
    md::set_chain_position(&f.chain_manager(), 5, &v);
    CHECK(f.e(4).definition.position.y == 2.0f);
    // An id nobody has changes nothing.
    const game::Vector3 w = {7.0f, 7.0f, 7.0f};
    md::set_chain_position(&f.chain_manager(), 42, &w);
    CHECK(f.e(1).definition.position.x == 0.0f);
    // The chain starts at the first emitter with the id, wherever it is in the list: chain 2 skips emitter 0.
    md::set_chain_position(&f.chain_manager(), 2, &w);
    CHECK(f.e(2).definition.position.x == 7.0f);
    CHECK(f.e(3).definition.position.x == 7.0f);
    CHECK(f.e(0).definition.position.x == 1.0f);
}

TEST_CASE("model chain: the direction is normalised in place once for each emitter, and stored after each") {
    ChainFixture f;
    game::Vector3 v = {3.0f, 0.0f, 4.0f};
    // The expected values: the vector after one, two and three normalisations.
    game::Vector3 a = v, b, c;
    game::math::normalize(&a, &a);
    b = a;
    game::math::normalize(&b, &b);
    c = b;
    game::math::normalize(&c, &c);
    md::set_chain_direction(&f.chain_manager(), 1, &v);
    CHECK(std::memcmp(&f.e(0).definition.direction, &a, 12) == 0);
    CHECK(std::memcmp(&f.e(2).definition.direction, &b, 12) == 0);
    CHECK(std::memcmp(&f.e(3).definition.direction, &c, 12) == 0);
    CHECK(std::memcmp(&v, &c, 12) == 0);
}

TEST_CASE("model chain: the blend factor is a dword copy, and keep_alive restarts the age") {
    ChainFixture f;
    f.e(0).age = 50;
    f.e(2).age = 60;
    md::set_chain_keep_alive(&f.chain_manager(), 1, 1);
    CHECK(f.e(0).keep_alive == 1);
    CHECK(f.e(0).age == 0);
    CHECK(f.e(2).age == 0);
    CHECK(f.e(3).keep_alive == 1);
    CHECK(f.e(1).keep_alive == 0);
    md::set_chain_blend_factor(&f.chain_manager(), 2, 0x7FA00001u);   // a signaling-looking NaN kept as it is
    CHECK(bits_of(f.e(2).blend_factor) == 0x7FA00001u);
    CHECK(bits_of(f.e(3).blend_factor) == 0x7FA00001u);
    CHECK(bits_of(f.e(0).blend_factor) == 0u);
}

TEST_CASE("model chain: chain_missing says whether an id is absent, and stores it") {
    ChainFixture f;
    CHECK(md::chain_missing(&f.chain_manager(), 9) == 0u);
    CHECK(f.dword(0x00251DD4) == 0u);
    CHECK(md::chain_missing(&f.chain_manager(), 77) == 1u);
    CHECK(f.dword(0x00251DD4) == 1u);
}

TEST_CASE("model chain: killing a chain kills its tail first, then each emitter and its children") {
    ChainFixture f;
    // Emitter 3 has a child task.
    const xmem::GuestAddr child = test_support::ModelFixture::kSpare + 0x1000;
    f.at<tk::Task>(child).id = 0x1100;
    f.e(3).task.first_child = xmem::GuestPtr<tk::Task>::at(child);
    md::kill_chain(&f.chain_manager(), 1);
    CHECK(f.killed(0));
    CHECK(f.killed(2));
    CHECK(f.killed(3));
    CHECK((f.at<tk::Task>(child).flags & tk::kFlagKilled) != 0);
    CHECK(!f.killed(1));
    CHECK(!f.killed(4));
    // An absent id kills nothing.
    md::kill_chain(&f.chain_manager(), 123);
    CHECK(!f.killed(1));
}

TEST_CASE("model chain: killing a kind kills the chain of each emitter of it") {
    ChainFixture f;
    md::kill_kind(&f.chain_manager(), 11);   // emitter 1 only
    CHECK(f.killed(1));
    CHECK(!f.killed(0));
    md::kill_kind(&f.chain_manager(), 12);   // emitter 3, whose chain id 3 is also the tail of chain 1
    CHECK(f.killed(3));
    CHECK(!f.killed(0));
    CHECK(!f.killed(2));
}

TEST_CASE("model chain: killing everything kills every emitter") {
    ChainFixture f;
    md::kill_all_chains(&f.chain_manager());
    for (uint32_t n = 0; n < 5; ++n) {
        CAPTURE(n);
        CHECK(f.killed(n));
    }
}

TEST_CASE("model chain: the cdecl wrappers find the game's task 0xE8 and do nothing without it") {
    ChainFixture f;
    const game::Vector3 v = {4.0f, 5.0f, 6.0f};
    md::set_game_chain_position(1, &v);   // no task 0xE8 yet
    CHECK(f.e(0).definition.position.x == 0.0f);
    f.manager().tasks[0xE8] = xmem::GuestPtr<tk::Task>::at(test_support::ModelFixture::kChainManager);
    md::set_game_chain_position(1, &v);
    CHECK(f.e(0).definition.position.x == 4.0f);
    CHECK(f.e(3).definition.position.z == 6.0f);
    game::Vector3 d = {0.0f, 3.0f, 4.0f};
    md::set_game_chain_direction(9, &d);
    game::Vector3 expected = {0.0f, 3.0f, 4.0f};
    game::math::normalize(&expected, &expected);
    CHECK(std::memcmp(&f.e(1).definition.direction, &expected, 12) == 0);
    f.e(0).age = 5;
    md::clear_game_chain(1);   // task::clear_chain clears the chains' duration (chain_state)
    CHECK(f.e(0).duration == 0);
    md::kill_game_chain(9);
    CHECK(f.killed(1));
    md::kill_game_kind(12);
    CHECK(f.killed(3));
    md::kill_game_chains();
    CHECK(f.killed(4));
}
