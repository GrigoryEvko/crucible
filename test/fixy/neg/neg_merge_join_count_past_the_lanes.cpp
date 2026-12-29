// Negative-compile test.  This file must fail to compile.
//
// The caller asks for three first producers and two lanes.  Each producer has a lane of its own, so
// one of the three would have none (the lanes of fixy/concurrent/ProducerPool.h).
//
// Expected diagnostic: the constraint of JoinCount::constant, which bounds the first count.

#include <fixy/concurrent/MergeChannel.h>
#include <foundation/effects/Ctx.h>

#include <utility>

int main() {
    namespace cc = ::fixy::concurrent;
    using Shape = cc::Late<cc::MergeOf<int, cc::LaneCells{8}, cc::LaneCount{4}>>;
    static_cast<void>(Shape::producer_count::constant<3, 2>());
    return 0;
}
