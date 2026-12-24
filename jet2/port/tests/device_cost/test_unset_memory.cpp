// Vectors whose new elements keep what their memory held.
#include <numeric>

#include "doctest.h"
#include "unset_memory.h"

using jet2::device::UnsetVector;

TEST_CASE("a resize within the room of an unset vector leaves the memory as it was") {
    UnsetVector<float> values(64);
    std::iota(values.begin(), values.end(), 1.0f);
    const float * const memory = values.data();
    values.resize(3);
    values.resize(64);
    REQUIRE(values.data() == memory);
    for (int i = 0; i < 64; i++) CHECK(values[i] == float(i + 1));
}

TEST_CASE("an unset vector keeps its elements when it grows, and takes values as any other") {
    UnsetVector<uint32_t> values;
    for (uint32_t i = 0; i < 1000; i++) values.push_back(i * 3);
    values.resize(5000);
    for (uint32_t i = 0; i < 1000; i++) REQUIRE(values[i] == i * 3);
    values.assign(4, 7u);
    CHECK(values == UnsetVector<uint32_t>{ 7, 7, 7, 7 });
    const UnsetVector<uint32_t> copy = values;
    CHECK(copy == values);
}
