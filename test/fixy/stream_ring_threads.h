#pragma once

// The waits and the doors of the tests with two threads over fixy/concurrent/StreamRing.h:
// test_stream_ring_threads.cpp and test_stream_ring_takes.cpp.

#include "stream_ring_walk.h"

#include <fixy/concurrent/EventCount.h>

#include <cstdint>

namespace fixy_test::stream_ring {

using ::fixy::concurrent::operator""_us;

// The waits of two threads.  A side whose ring is full or empty spins for a short
// time and then parks on the event count that the other side notifies after each of
// its calls.
//
// The pop of the last item of a full ring publishes a tail.  The room holds more
// items than one line, so that pop goes on to a line after the published tail.  So
// a parked producer always gets its room.
struct Waits final {
    using Policy = ::fixy::concurrent::SpinFor<2_us>;
    ::fixy::concurrent::EventCount items{};
    ::fixy::concurrent::EventCount room{};
};

// The door by which a consumer takes its items.
enum class TakeBy : std::uint8_t {
    pop,
    batch,
    visit,
};

}  // namespace fixy_test::stream_ring
