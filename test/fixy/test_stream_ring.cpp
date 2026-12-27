// The walks of stream_ring_walk.h over the stream rings whose lines hold their count: 56, 14
// and 7 items for a line, and 3 items of 16 bytes.

#include "stream_ring_walk.h"

#include <cstdint>

int main() {
    using namespace fixy_test::stream_ring;
    test_on_one_thread<Stream<std::uint8_t, 100>>();
    test_on_one_thread<Stream<std::uint32_t, 64>>();
    test_on_one_thread<Stream<std::uint64_t, 1>>();
    test_on_one_thread<Stream<std::uint64_t, 2>>();
    test_on_one_thread<Stream<std::uint64_t, 7>>();
    test_on_one_thread<Stream<std::uint64_t, 64>>();
    test_on_one_thread<Stream<std::uint64_t, 512>>();
    test_on_one_thread<Stream<std::uint64_t, 1000>>();
    test_on_one_thread<Stream<Wide<2>, 64, CountPlace::in_the_line>>();
    return 0;
}
