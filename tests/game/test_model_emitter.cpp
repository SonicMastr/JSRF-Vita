// The emitter's per-frame functions (0x00061F10, 0x00060470, 0x000612D0, 0x0005FE80, 0x00060300, 0x00060A40), on guest
// memory holding an emitter, its particles, the constants, the matrix stack and a task manager.
#include <doctest/doctest.h>

#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <vector>

#include "crt/malloc.h"
#include "model_fixture.h"

namespace md = game::model;
using test_support::bits_of;

namespace {

float float_of_bits(uint32_t b) {
    float f;
    std::memcpy(&f, &b, 4);
    return f;
}

// A view matrix that makes the depth z * m22 + y * m12 + x * m02 + m32.
void set_view(md::Emitter& e, float m02, float m12, float m22, float m32) {
    e.view_matrix.m[0][2] = m02;
    e.view_matrix.m[1][2] = m12;
    e.view_matrix.m[2][2] = m22;
    e.view_matrix.m[3][2] = m32;
}

}  // namespace

TEST_CASE("model emitter: the layout is the original's offsets") {
    CHECK(offsetof(md::Emitter, definition) + offsetof(md::Definition, capacity) == 0x3C8);
    CHECK(offsetof(md::Emitter, definition) + offsetof(md::Definition, space_mode) == 0x778);
    CHECK(offsetof(md::Emitter, definition) + offsetof(md::Definition, position) == 0x27C);
    CHECK(offsetof(md::Emitter, definition) + offsetof(md::Definition, direction) == 0x288);
    CHECK(offsetof(md::Emitter, view_matrix) + 8 == 0x9C);
    CHECK(offsetof(md::Emitter, pairs) == 0x12C);
    CHECK(offsetof(md::Particle, extra) == 0x78);
}

TEST_CASE("model emitter: the visible particles are keyed by depth and sorted nearest last") {
    test_support::ModelFixture f;
    md::Emitter& e = f.emitter();
    e.definition.capacity = 5;
    set_view(e, 0.0f, 0.0f, 1.0f, 10.0f);
    e.sort_keys = xmem::GuestPtr<float>::at(test_support::ModelFixture::kSpare);
    e.sort_values = xmem::GuestPtr<int32_t>::at(test_support::ModelFixture::kSpare + 0x100);
    e.sorted_count = 99;
    f.particle(0).position = {0.0f, 0.0f, -20.0f};   // depth -10: behind the viewer, left out
    f.particle(1).position = {0.0f, 0.0f, 5.0f};     // 15
    f.particle(2).position = {0.0f, 0.0f, 3.0f};     // 13
    // slot 3 is empty
    f.particle(4).position = {0.0f, 0.0f, 8.0f};     // 18
    f.at<uint32_t>(test_support::ModelFixture::kParticleArray + 12) = 0;
    md::sort_visible_particles(&e);
    CHECK(e.sorted_count == 3);
    const float* keys = e.sort_keys.get();
    const int32_t* values = e.sort_values.get();
    // Descending: the largest depth first.
    CHECK(keys[0] == 18.0f);
    CHECK(values[0] == 4);
    CHECK(keys[1] == 15.0f);
    CHECK(values[1] == 1);
    CHECK(keys[2] == 13.0f);
    CHECK(values[2] == 2);
}

TEST_CASE("model emitter: a depth of exactly zero is kept, and a NaN depth too") {
    test_support::ModelFixture f;
    md::Emitter& e = f.emitter();
    e.definition.capacity = 3;
    set_view(e, 0.0f, 0.0f, 1.0f, 0.0f);
    e.sort_keys = xmem::GuestPtr<float>::at(test_support::ModelFixture::kSpare);
    e.sort_values = xmem::GuestPtr<int32_t>::at(test_support::ModelFixture::kSpare + 0x100);
    f.particle(0).position = {0.0f, 0.0f, 0.0f};
    f.particle(1).position = {0.0f, 0.0f, -0.0f};
    f.particle(2).position = {0.0f, 0.0f, std::numeric_limits<float>::quiet_NaN()};
    md::sort_visible_particles(&e);
    CHECK(e.sorted_count == 3);   // a NaN stops the partition scans, so the order is the sort's own; the count is all three
}

TEST_CASE("model emitter: the depth keeps z unrounded and rounds x and y to floats in the definition's own space") {
    test_support::ModelFixture f;
    md::Emitter& e = f.emitter();
    e.definition.capacity = 1;
    e.definition.space_mode = 1;
    e.definition.position = {1.0f, 0.0f, 1.0f};
    e.sort_keys = xmem::GuestPtr<float>::at(test_support::ModelFixture::kSpare);
    e.sort_values = xmem::GuestPtr<int32_t>::at(test_support::ModelFixture::kSpare + 0x100);
    // z: 16777216 + 1 = 16777217 stays a double through the multiply by 0.5: 8388608.5, a float.
    set_view(e, 0.0f, 0.0f, 0.5f, 0.0f);
    f.particle(0).position = {0.0f, 0.0f, 16777216.0f};
    md::sort_visible_particles(&e);
    CHECK(e.sort_keys.get()[0] == 8388608.5f);
    // x: 16777216 + 1 is rounded to the float 16777216 before the multiply: 8388608.
    set_view(e, 0.5f, 0.0f, 0.0f, 0.0f);
    f.particle(0).position = {16777216.0f, 0.0f, 0.0f};
    md::sort_visible_particles(&e);
    CHECK(e.sort_keys.get()[0] == 8388608.0f);
}

TEST_CASE("model emitter: sort_depths sorts both arrays together, either way") {
    test_support::ModelFixture f;
    md::Emitter& e = f.emitter();
    e.sort_keys = xmem::GuestPtr<float>::at(test_support::ModelFixture::kSpare);
    e.sort_values = xmem::GuestPtr<int32_t>::at(test_support::ModelFixture::kSpare + 0x100);
    const float input[] = {3.0f, 1.0f, 2.0f, 5.0f, 4.0f, 0.5f, 9.0f, 7.5f, 7.5f, -2.0f};
    const int n = int(sizeof input / sizeof input[0]);
    for (int descending = 0; descending < 2; ++descending) {
        for (int i = 0; i < n; ++i) {
            e.sort_keys[size_t(i)] = input[i];
            e.sort_values[size_t(i)] = 100 + i;
        }
        md::sort_depths(&e, descending, 0, n - 1);
        for (int i = 0; i < n; ++i) {
            CAPTURE(descending);
            CAPTURE(i);
            if (i > 0) CHECK((descending ? e.sort_keys[size_t(i - 1)] >= e.sort_keys[size_t(i)]
                                         : e.sort_keys[size_t(i - 1)] <= e.sort_keys[size_t(i)]));
            // Each value is still with its key.
            CHECK(input[e.sort_values[size_t(i)] - 100] == e.sort_keys[size_t(i)]);
        }
    }
}

TEST_CASE("model emitter: sort_depths on two keys swaps them, and only inside [low, high]") {
    test_support::ModelFixture f;
    md::Emitter& e = f.emitter();
    e.sort_keys = xmem::GuestPtr<float>::at(test_support::ModelFixture::kSpare);
    e.sort_values = xmem::GuestPtr<int32_t>::at(test_support::ModelFixture::kSpare + 0x100);
    const float input[] = {9.0f, 2.0f, 1.0f, 0.0f};
    for (int i = 0; i < 4; ++i) {
        e.sort_keys[size_t(i)] = input[i];
        e.sort_values[size_t(i)] = i;
    }
    md::sort_depths(&e, 0, 1, 2);   // the pair 2.0, 1.0: pivot 1.5, no scan moves, one swap
    CHECK(e.sort_keys[0] == 9.0f);
    CHECK(e.sort_keys[1] == 1.0f);
    CHECK(e.sort_keys[2] == 2.0f);
    CHECK(e.sort_keys[3] == 0.0f);
    CHECK(e.sort_values[1] == 2);
    CHECK(e.sort_values[2] == 1);
    // A range of one, or an empty one: nothing happens.
    md::sort_depths(&e, 0, 2, 2);
    md::sort_depths(&e, 0, 3, 1);
    CHECK(e.sort_keys[2] == 2.0f);
}

TEST_CASE("model emitter: a signaling NaN key that the swap moves through the x87 comes out quiet") {
    test_support::ModelFixture f;
    md::Emitter& e = f.emitter();
    e.sort_keys = xmem::GuestPtr<float>::at(test_support::ModelFixture::kSpare);
    e.sort_values = xmem::GuestPtr<int32_t>::at(test_support::ModelFixture::kSpare + 0x100);
    // The pivot is NaN, so neither scan moves and the pair is swapped: the key from the left goes through FLD/FSTP.
    e.sort_keys[0] = float_of_bits(0x7F800001u);
    e.sort_keys[1] = 5.0f;
    e.sort_values[0] = 10;
    e.sort_values[1] = 20;
    md::sort_depths(&e, 0, 0, 1);
    CHECK(bits_of(e.sort_keys[0]) == bits_of(5.0f));
    CHECK(bits_of(e.sort_keys[1]) == 0x7FC00001u);
    CHECK(e.sort_values[0] == 20);
    CHECK(e.sort_values[1] == 10);
}

namespace {

// Records the blocks the emitter frees instead of freeing them (the CRT's free filter).
std::vector<xmem::GuestAddr>* g_freed = nullptr;
bool record_free(xmem::GuestAddr pointer) {
    g_freed->push_back(pointer);
    return true;
}

struct FreeRecorder {
    std::vector<xmem::GuestAddr> freed;
    FreeRecorder() {
        g_freed = &freed;
        game::crt::set_free_filter(&record_free);
    }
    ~FreeRecorder() {
        game::crt::set_free_filter(nullptr);
        g_freed = nullptr;
    }
};

}  // namespace

TEST_CASE("model emitter: a tick ages the particles and the emitter, and counts the tick") {
    test_support::ModelFixture f;
    FreeRecorder recorder;
    md::Emitter& e = f.emitter();
    e.active = 1;
    e.definition.capacity = 3;
    e.duration = -1;
    e.age = 7;
    f.particle(0).life = 10;
    f.particle(0).age = 4;
    f.particle(1).life = -1;   // for ever
    f.particle(1).age = 100;
    f.at<uint32_t>(test_support::ModelFixture::kParticleArray + 8) = 0;   // slot 2 is empty
    e.particle_count = 2;
    md::tick_particles(&e);
    CHECK(f.particle(0).age == 5);
    CHECK(f.particle(1).age == 101);
    CHECK(e.age == 8);   // a negative duration never runs out
    CHECK(e.tick_count == 1);
    CHECK(e.particle_count == 2);
    CHECK(recorder.freed.empty());
}

TEST_CASE("model emitter: an inactive emitter ages only itself, up to its duration") {
    test_support::ModelFixture f;
    FreeRecorder recorder;
    md::Emitter& e = f.emitter();
    e.active = 0;
    e.definition.capacity = 1;
    f.particle(0).life = 1;
    f.particle(0).age = 5;
    e.duration = 8;
    e.age = 7;
    md::tick_particles(&e);
    CHECK(f.particle(0).age == 5);   // not touched
    CHECK(e.age == 8);
    md::tick_particles(&e);
    CHECK(e.age == 8);   // the duration has run out
    CHECK(e.tick_count == 2);
}

TEST_CASE("model emitter: a particle whose life is over is freed with its extra block, and its slot cleared") {
    test_support::ModelFixture f;
    FreeRecorder recorder;
    md::Emitter& e = f.emitter();
    e.active = 1;
    e.definition.capacity = 2;
    e.duration = -1;
    e.particle_count = 2;
    md::Particle& p0 = f.particle(0);
    p0.life = 5;
    p0.age = 4;           // becomes 5: over
    p0.extra = 0x00297000;
    md::Particle& p1 = f.particle(1);
    p1.life = 6;
    p1.age = 1;
    md::tick_particles(&e);
    REQUIRE(recorder.freed.size() == 2);
    CHECK(recorder.freed[0] == 0x00297000u);   // the extra block first
    CHECK(recorder.freed[1] == test_support::ModelFixture::kParticles);
    CHECK(f.dword(test_support::ModelFixture::kParticleArray) == 0u);
    CHECK(f.dword(test_support::ModelFixture::kParticleArray + 4) == test_support::ModelFixture::kParticles + 0x100);
    CHECK(e.particle_count == 1);
    CHECK(p1.age == 2);
}

TEST_CASE("model emitter: an emitter of a kind with flag 4 ends with its last particle once its duration is over") {
    test_support::ModelFixture f;
    FreeRecorder recorder;
    md::Emitter& e = f.emitter();
    e.task.id = 0x1500;
    f.at<uint8_t>(md::kKindTable + 4 + 40 * 3) = 4;   // kind 3 has flag 4
    e.kind = 3;
    e.active = 1;
    e.definition.capacity = 1;
    e.duration = 10;
    e.age = 10;
    e.particle_count = 1;
    md::Particle& p = f.particle(0);
    p.life = 1;
    p.age = 0;
    md::tick_particles(&e);
    CHECK((e.task.flags & game::task::kFlagKilled) != 0);
    CHECK(e.tick_count == 0);   // the end returns before the tick count
    // With keep_alive set the second ending (no particle left) does not apply, and the tick goes on.
    md::Emitter& e2 = f.at<md::Emitter>(test_support::ModelFixture::kSpare);
    e2.task.id = 0x1501;
    e2.kind = 3;
    e2.keep_alive = 1;
    e2.duration = 3;
    e2.age = 3;
    e2.particle_count = 0;
    md::tick_particles(&e2);
    CHECK((e2.task.flags & game::task::kFlagKilled) == 0);
    CHECK(e2.tick_count == 1);
}

TEST_CASE("model emitter: the fade is 0 beyond the far distance, 1 within the near one, and linear between") {
    test_support::ModelFixture f;
    md::Emitter& e = f.emitter();
    // The view matrix is the identity.
    for (int r = 0; r < 4; ++r)
        for (int c = 0; c < 4; ++c) e.view_matrix.m[r][c] = r == c ? 1.0f : 0.0f;
    e.fade_start = 2.0f;
    e.fade_end = 10.0f;
    const game::matrix::Matrix before = f.current_matrix();
    const uint32_t cell = f.dword(game::matrix::kCurrentCell);
    e.definition.position = {3.0f, 99.0f, 4.0f};   // the distance in x and z: 5
    CHECK(md::fade_by_distance(&e) == 1u);
    CHECK(e.alpha == 0.625f);   // 1 - (5 - 2) / (10 - 2)
    CHECK(e.visible_ticks == 1);
    CHECK(std::memcmp(&before, &f.current_matrix(), sizeof before) == 0);
    CHECK(f.dword(game::matrix::kCurrentCell) == cell);
    e.definition.position = {1.0f, 0.0f, 1.0f};   // 1.414...: within the near distance
    CHECK(md::fade_by_distance(&e) == 1u);
    CHECK(e.alpha == 1.0f);
    CHECK(e.visible_ticks == 2);
    e.definition.position = {0.0f, 0.0f, 11.0f};
    CHECK(md::fade_by_distance(&e) == 0u);
    CHECK(e.alpha == 0.0f);
    CHECK(e.visible_ticks == 2);
    e.definition.position = {0.0f, 0.0f, 10.0f};   // exactly the far distance is still visible
    CHECK(md::fade_by_distance(&e) == 1u);
    CHECK(e.alpha == 0.0f);   // 1 - (10 - 2) / 8
    CHECK(e.visible_ticks == 3);
    e.definition.position = {0.0f, 0.0f, 2.0f};   // exactly the near distance
    md::fade_by_distance(&e);
    CHECK(e.alpha == 1.0f);
    // A NaN distance is neither beyond the far distance nor within the near one.
    e.definition.position = {std::numeric_limits<float>::quiet_NaN(), 0.0f, 0.0f};
    CHECK(md::fade_by_distance(&e) == 1u);
    CHECK(std::isnan(e.alpha));
}

TEST_CASE("model emitter: the view-plane distance is a double sum rounded to a float once, then square-rooted") {
    test_support::ModelFixture f;
    md::Emitter& e = f.emitter();
    for (int r = 0; r < 4; ++r)
        for (int c = 0; c < 4; ++c) e.view_matrix.m[r][c] = r == c ? 1.0f : 0.0f;
    e.fade_start = 0.0f;
    e.fade_end = 100.0f;
    e.definition.position = {0.1f, 0.0f, 0.2f};
    md::fade_by_distance(&e);
    const float sum = float(double(0.2f) * double(0.2f) + double(0.1f) * double(0.1f));
    const float distance = std::sqrt(sum);
    CHECK(e.alpha == float(1.0 - double(distance) / 100.0));
}

namespace {

struct PairFixture : test_support::ModelFixture {
    PairFixture() {
        md::Emitter& e = emitter();
        e.pair_count = 2;
        e.pairs[0].id = 1;
        e.pairs[0].value = 5.0f;
        e.pairs[1].id = 2;
        e.pairs[1].value = 50.0f;
        e.definition.position = {100.0f, 10.0f, 1000.0f};
    }
};

}  // namespace

TEST_CASE("model emitter: locate_pair says -1 when the bound lies inside the range ends, 1 for the other order, else 0") {
    PairFixture f;
    md::Emitter& e = f.emitter();
    float out = -1.0f;
    // Component 1: the bound 5. [2 - 1, 9 - 1] = [1, 8] contains it.
    CHECK(md::locate_pair(&e, 1, 2.0f, 9.0f, &out, 1.0f, 1.0f) == -1);
    CHECK(out == 5.0f);
    // The ends in the other order: first 7, second 3: second + 0.5 <= 5 and first + 0.5 >= 5.
    out = -1.0f;
    CHECK(md::locate_pair(&e, 1, 7.0f, 3.0f, &out, 0.5f, 0.5f) == 1);
    CHECK(out == 5.0f);
    // Neither: 0 for this pair, the value still written; with no later pair the result is 0.
    out = -1.0f;
    CHECK(md::locate_pair(&e, 1, 6.0f, 20.0f, &out, 0.0f, 0.0f) == 0);   // first - 0 = 6 > 5, 20 + 0 > 5
    CHECK(out == 5.0f);
    // No pair has the component.
    out = -1.0f;
    CHECK(md::locate_pair(&e, 7, 0.0f, 100.0f, &out, 0.0f, 0.0f) == 0);
    CHECK(out == -1.0f);
    // A NaN end fails every compare.
    out = -1.0f;
    CHECK(md::locate_pair(&e, 1, std::numeric_limits<float>::quiet_NaN(), 9.0f, &out, 1.0f, 1.0f) == 0);
    CHECK(out == 5.0f);
    // Equal ends count: first - margin == bound and second - margin == bound.
    CHECK(md::locate_pair(&e, 1, 6.0f, 6.0f, &out, 1.0f, 1.0f) == -1);
}

TEST_CASE("model emitter: in space mode 1 locate_pair moves both ends by the position and takes it off the bound again") {
    PairFixture f;
    md::Emitter& e = f.emitter();
    e.definition.space_mode = 1;
    float out = 0.0f;
    // Component 1's position is 10: [2 + 10 - 1, 9 + 10 - 1] = [11, 18] does not contain 5 -> not -1 (first - 1 = 11 > 5).
    CHECK(md::locate_pair(&e, 1, 2.0f, 9.0f, &out, 1.0f, 1.0f) == 0);
    // With the ends -6 and 0: -6 + 10 - 1 = 3 <= 5 and 0 + 10 - 1 = 9 >= 5: -1, and the bound minus the position: -5.
    CHECK(md::locate_pair(&e, 1, -6.0f, 0.0f, &out, 1.0f, 1.0f) == -1);
    CHECK(out == -5.0f);
    // The other order: second + m <= 5 and first + m >= 5: first = -4, second = -6, margins 0.5: -6 + 10 + 0.5 = 4.5 <= 5;
    // -4 + 10 + 0.5 = 6.5 >= 5; and the first test fails: -4 + 10 - 0.5 = 5.5 > 5.
    CHECK(md::locate_pair(&e, 1, -4.0f, -6.0f, &out, 0.5f, 0.5f) == 1);
    CHECK(out == -5.0f);
}

TEST_CASE("model emitter: emitter_bytes sizes an emitter from three ints, the capacity and the mode") {
    md::Definition d = {};
    d.blended_int_25c = 2;
    d.blended_int_21c = 10;
    d.blended_int_210 = 20;
    d.capacity = 100;
    d.mode = 0;
    // (2 + 1) * 10 * 20 = 600; 600 / 60 + 1 = 11 particles; 0x1558 + 11 * 181 + 2 * 12 = 7479; mode 0 adds 11 * 16.
    CHECK(md::emitter_bytes(&d) == 7479u + 176u);
    d.mode = 1;
    CHECK(md::emitter_bytes(&d) == 7479u + 264u);
    d.mode = 2;
    CHECK(md::emitter_bytes(&d) == 7479u + 1232u);
    d.mode = 3;
    CHECK(md::emitter_bytes(&d) == 7479u);
    // The capacity caps the count: 5 particles.
    d.capacity = 5;
    d.mode = 0;
    CHECK(md::emitter_bytes(&d) == 0x1558u + 5u * 181u + 24u + 5u * 16u);
    // A negative product divides toward zero: -61 / 60 = -1, plus one is 0 particles.
    d.capacity = 100;
    d.blended_int_25c = 0;
    d.blended_int_21c = -61;
    d.blended_int_210 = 1;
    CHECK(md::emitter_bytes(&d) == 0x1558u + 0u + 0u + 0u);
    // The product wraps in 32 bits (IMUL): 65536 * 65536 is 0.
    d.blended_int_25c = 65535;
    d.blended_int_21c = 65536;
    d.blended_int_210 = 1;
    CHECK(md::emitter_bytes(&d) == 0x1558u + 1u * 181u + 65535u * 12u + 16u);
}
