// A stream ring takes as many items as its room and not one more, and it gives each of them back.
// The room is the capacity and the items of one line.  The rings have 56 and 7 items for a line
// that holds its count, and 3 items of 16 bytes.  With one count for all lines, 4 items of 16 bytes
// fill a line.

#include "stream_ring_walk.h"

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

using namespace fixy_test::stream_ring;

// The consumer leaves one item in the ring, so the tail stands one slot earlier in its line after
// each lap.  Thus the last item of a full ring goes into each slot of a line in turn.
template <class Ring>
void test_a_full_ring_takes_its_room() {
    Walked<Ring> walked{};
    constexpr std::uint64_t kRoom = Walked<Ring>::kRoom;
    static_assert(Ring::most_items == kRoom);
    constexpr std::size_t kBatch = Ring::channel_capacity < 16 ? Ring::channel_capacity : 16;
    for (std::uint64_t lap = 0; lap < 3 * Ring::line_items + 3; ++lap) {
        {
            auto producer = walked.open_producer();
            if (lap % 2 == 0) {
                while (walked.push(producer)) {}
            } else {
                while (walked.waiting() < kRoom)
                    walked.push_batch(producer, Ring::channel_capacity);
            }
            CRUCIBLE_TEST_ASSERT(kTest, walked.waiting() == kRoom && !walked.push(producer));
        }
        // The next producer finds the ring full.
        auto next = walked.open_producer();
        CRUCIBLE_TEST_ASSERT(kTest, !walked.push(next));
        walked.look();
        auto consumer = walked.open_consumer();
        while (lap % 3 == 1 && walked.waiting() > Ring::visit_bound)
            walked.visit(consumer);
        while (lap % 3 == 2 && walked.waiting() > kBatch)
            walked.template pop_batch<kBatch>(consumer);
        while (walked.waiting() > 1)
            CRUCIBLE_TEST_ASSERT(kTest, walked.pop(consumer));
        walked.end_consumer(std::move(consumer));
    }
}

}  // namespace

int main() {
    // The rings whose push steps its cursor alone.  The room ends 1, 2 and 4 slots past a line, and
    // with 3584 cells at the end of one.
    test_a_full_ring_takes_its_room<Stream<std::uint64_t, 512>>();
    test_a_full_ring_takes_its_room<Stream<std::uint64_t, 1024>>();
    test_a_full_ring_takes_its_room<Stream<std::uint64_t, 2048>>();
    test_a_full_ring_takes_its_room<Stream<std::uint64_t, 3584>>();
    // Other rings whose room ends inside a line.
    test_a_full_ring_takes_its_room<Stream<std::uint64_t, 1>>();
    test_a_full_ring_takes_its_room<Stream<std::uint8_t, 100>>();
    test_a_full_ring_takes_its_room<Stream<Wide<2>, 64, CountPlace::in_the_line>>();
    test_a_full_ring_takes_its_room<Stream<Wide<2>, 5>>();
    return 0;
}
