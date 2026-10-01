#include <doctest/doctest.h>

TEST_CASE("test binary targets the architecture CMake configured") {
    CHECK(sizeof(void*) == JSRF_EXPECTED_POINTER_SIZE);
}
