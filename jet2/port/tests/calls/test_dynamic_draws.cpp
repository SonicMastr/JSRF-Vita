// The two pure steps of an indexed draw from a dynamic buffer (spec M30-D13): the range of its indices, and its indices
// counted from the lowest of them; and the bytes the indices take in their record.
#include <stdint.h>

#include <vector>

#include "doctest.h"
#include "dynamic_draws.h"
#include "records.h"

using jet2::calls::index_range;
using jet2::calls::IndexRange;
using jet2::calls::padded_index_bytes;
using jet2::calls::rebase_indices;

namespace {

std::vector<uint16_t> rebased(const std::vector<uint16_t>& indices) {
    const uint32_t count = static_cast<uint32_t>(indices.size());
    std::vector<uint16_t> out(count);
    rebase_indices(indices.data(), count, index_range(indices.data(), count).lowest, out.data());
    return out;
}

}  // namespace

TEST_CASE("dynamic draws: the lowest and the highest of the indices") {
    const uint16_t indices[] = {7, 3, 9, 3, 5};   // neither first nor last is the lowest or the highest
    const IndexRange range = index_range(indices, 5);
    CHECK(range.lowest == 3);
    CHECK(range.highest == 9);
    const uint16_t one[] = {65535};
    CHECK(index_range(one, 1).lowest == 65535);
    CHECK(index_range(one, 1).highest == 65535);
}

TEST_CASE("dynamic draws: indices counted from the lowest of them") {
    CHECK(rebased({7, 3, 9, 3, 5}) == std::vector<uint16_t>{4, 0, 6, 0, 2});   // a lowest that is not 0, repeated
    CHECK(rebased({65535, 2}) == std::vector<uint16_t>{65533, 0});
    CHECK(rebased({42}) == std::vector<uint16_t>{0});
}

TEST_CASE("dynamic draws: the indices of a record end on a multiple of 4 bytes") {
    CHECK(padded_index_bytes(1) == 4);
    CHECK(padded_index_bytes(2) == 4);
    CHECK(padded_index_bytes(5) == 12);
    CHECK(padded_index_bytes(6) == 12);
}
