// Negative-compile test.  This file must fail to compile.
//
// Only the proof of a lane opens its producer (the writers of
// fixy/concurrent/LaneRing.h).  An index names a lane, but each thread can name
// it, so an open with an index would give two producers of one lane.
//
// Expected diagnostic: the index of a lane does not convert to the proof of a
// lane.

#include <fixy/concurrent/LaneRing.h>

namespace {

namespace cc = ::fixy::concurrent;

struct Owner final {};

using Lanes = cc::LaneRing<int, 8, cc::LaneCount{2}, Owner>;

[[maybe_unused]] bool open_by_index(Lanes& ring) noexcept {
    Lanes::LaneProducer producer = ring.open_lane(Lanes::lane_index{::foundation::core::index<1>()});
    return ring.try_push(producer, 7);
}

}  // namespace

int main() { return 0; }
