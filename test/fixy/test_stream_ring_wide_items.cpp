// The walks of stream_ring_walk.h over the stream rings whose count has a line of its own:
// 4 items of 16 bytes for a line, 8 items of 24 bytes or 4 of 48 for three lines of the
// cache, and 8 items of 8 bytes for a line.  The larger ring of 24-byte items stores into the
// lines that it read (the lines that come back).

#include "stream_ring_walk.h"

#include <cstdint>

int main() {
    using namespace fixy_test::stream_ring;
    test_on_one_thread<Stream<Wide<2>, 1>>();
    test_on_one_thread<Stream<Wide<2>, 5>>();
    test_on_one_thread<Stream<Wide<2>, 256>>();
    test_on_one_thread<Stream<Wide<3>, 64>>();
    test_on_one_thread<Stream<Wide<3>, 1536>>();
    test_on_one_thread<Stream<Wide<6>, 48>>();
    test_on_one_thread<Stream<std::uint64_t, 64, CountPlace::in_its_own_line>>();
    return 0;
}
