// The words of a kept draw's buffers that are read at every use (geometry_sample.h).
#include "doctest.h"

#include <stdint.h>
#include <vector>

#include "geometry_sample.h"

using jet2::device::GeometrySample;

namespace {

std::vector<uint8_t> bytes_of(size_t count, uint8_t seed) {
    std::vector<uint8_t> bytes(count);
    for (size_t i = 0; i < count; i++) bytes[i] = uint8_t(i * 29 + seed);
    return bytes;
}

// How many of the next four uses see the buffers as they were sampled.
unsigned same_in_four(GeometrySample & sample, const std::vector<uint8_t> & vertices,
                      const std::vector<uint8_t> * indices) {
    unsigned same = 0;
    for (unsigned use = 0; use < GeometrySample::kPlaces; use++)
        same += sample.same_at_next_place(vertices.data(), vertices.size(), indices ? indices->data() : nullptr,
                                          indices ? indices->size() : 0);
    return same;
}

}  // namespace

TEST_CASE("the places are the first and last words and those a third and two thirds in") {
    CHECK(GeometrySample::place(1200, 0) == 0);
    CHECK(GeometrySample::place(1200, 1) == 400);
    CHECK(GeometrySample::place(1200, 2) == 800);
    CHECK(GeometrySample::place(1200, 3) == 1196);
    CHECK(GeometrySample::place(1201, 1) == 400);   // a multiple of four from the start
    CHECK(GeometrySample::place(1201, 3) == 1197);
}

TEST_CASE("no place reads past a short buffer") {
    for (size_t bytes = 4; bytes <= 64; bytes++)
        for (unsigned which = 0; which < GeometrySample::kPlaces; which++)
            CHECK(GeometrySample::place(bytes, which) + 4 <= bytes);
    for (size_t bytes = 0; bytes < 4; bytes++)
        for (unsigned which = 0; which < GeometrySample::kPlaces; which++) CHECK(GeometrySample::place(bytes, which) == 0);
}

TEST_CASE("buffers left alone are the same at every use") {
    const std::vector<uint8_t> vertices = bytes_of(960, 3), indices = bytes_of(180, 7);
    GeometrySample sample;
    sample.take(vertices.data(), vertices.size(), indices.data(), indices.size());
    for (int round = 0; round < 3; round++) CHECK(same_in_four(sample, vertices, &indices) == 4);
}

TEST_CASE("a change of one sampled word is seen within four uses, by the use that reads its place") {
    for (unsigned which = 0; which < GeometrySample::kPlaces; which++) {
        std::vector<uint8_t> vertices = bytes_of(960, 3), indices = bytes_of(180, 7);
        GeometrySample sample;
        sample.take(vertices.data(), vertices.size(), indices.data(), indices.size());
        vertices[GeometrySample::place(vertices.size(), which) + 1] ^= 0x10;
        CHECK(same_in_four(sample, vertices, &indices) == 3);
        vertices[GeometrySample::place(vertices.size(), which) + 1] ^= 0x10;
        indices[GeometrySample::place(indices.size(), which) + 2] ^= 0x01;
        CHECK(same_in_four(sample, vertices, &indices) == 3);
    }
}

TEST_CASE("a buffer rewritten whole is seen at the very next use, whichever place that reads") {
    for (unsigned uses_before = 0; uses_before < GeometrySample::kPlaces; uses_before++) {
        std::vector<uint8_t> vertices = bytes_of(960, 3), indices = bytes_of(180, 7);
        GeometrySample sample;
        sample.take(vertices.data(), vertices.size(), indices.data(), indices.size());
        for (unsigned use = 0; use < uses_before; use++)
            CHECK(sample.same_at_next_place(vertices.data(), vertices.size(), indices.data(), indices.size()));
        for (uint8_t & byte : indices) byte = uint8_t(~byte);
        CHECK_FALSE(sample.same_at_next_place(vertices.data(), vertices.size(), indices.data(), indices.size()));
    }
}

TEST_CASE("a look at every place sees any one sampled word change, and takes no turn") {
    std::vector<uint8_t> vertices = bytes_of(960, 3), indices = bytes_of(180, 7);
    GeometrySample sample;
    sample.take(vertices.data(), vertices.size(), indices.data(), indices.size());
    const auto same = [&] {
        return sample.same_at_every_place(vertices.data(), vertices.size(), indices.data(), indices.size());
    };
    CHECK(same());
    for (std::vector<uint8_t> * buffer : {&vertices, &indices})
        for (unsigned which = 0; which < GeometrySample::kPlaces; which++) {
            uint8_t & byte = (*buffer)[GeometrySample::place(buffer->size(), which) + 1];
            byte ^= 0x10;
            CHECK_FALSE(same());
            byte ^= 0x10;
        }
    CHECK(same());
    CHECK(same_in_four(sample, vertices, &indices) == 4);

    sample.take(vertices.data(), vertices.size(), nullptr, 0);
    CHECK(sample.same_at_every_place(vertices.data(), vertices.size(), nullptr, 0));
    vertices[0] ^= 1;
    CHECK_FALSE(sample.same_at_every_place(vertices.data(), vertices.size(), nullptr, 0));
}

TEST_CASE("a draw without indices samples its vertices alone") {
    std::vector<uint8_t> vertices = bytes_of(96, 5);
    GeometrySample sample;
    sample.take(vertices.data(), vertices.size(), nullptr, 0);
    CHECK(same_in_four(sample, vertices, nullptr) == 4);
    vertices[0] ^= 1;
    CHECK(same_in_four(sample, vertices, nullptr) == 3);
}

TEST_CASE("a buffer under four bytes is read whole at every use") {
    for (size_t count = 1; count < 4; count++) {
        std::vector<uint8_t> vertices = bytes_of(64, 1), indices = bytes_of(count, 9);
        indices.push_back(0x55);   // not part of the buffer
        GeometrySample sample;
        sample.take(vertices.data(), vertices.size(), indices.data(), count);
        indices[count] ^= 0xFF;
        for (unsigned use = 0; use < 4; use++)
            CHECK(sample.same_at_next_place(vertices.data(), vertices.size(), indices.data(), count));
        indices[count - 1] ^= 0x80;
        for (unsigned use = 0; use < 4; use++)
            CHECK_FALSE(sample.same_at_next_place(vertices.data(), vertices.size(), indices.data(), count));
    }
}

TEST_CASE("taking the sample again makes the buffers as they are now the same") {
    std::vector<uint8_t> vertices = bytes_of(960, 3), indices = bytes_of(180, 7);
    GeometrySample sample;
    sample.take(vertices.data(), vertices.size(), indices.data(), indices.size());
    for (uint8_t & byte : vertices) byte = uint8_t(byte + 1);
    CHECK(same_in_four(sample, vertices, &indices) == 0);
    sample.take(vertices.data(), vertices.size(), indices.data(), indices.size());
    CHECK(same_in_four(sample, vertices, &indices) == 4);
}
