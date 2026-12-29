// Negative-compile test.  This file must fail to compile.
//
// The proof of a withdrawal says that nobody pushes into its own channel.  The code receives through
// that proof with the consumer of a different channel, where a producer can still push.  The answer
// Drained would then be false (the withdrawal of fixy/concurrent/ProducerPool.h).
//
// Expected diagnostic: no receive of the proof takes a consumer with a different brand.

#include <fixy/concurrent/MergeChannel.h>
#include <foundation/effects/Ctx.h>

namespace {

namespace cc = ::fixy::concurrent;
struct OwnBrand final {};
struct OtherBrand final {};
using Shape = cc::Late<cc::MergeOf<int, cc::LaneCells{8}, cc::LaneCount{1}>>;
using AtRest = Shape::channel<OwnBrand>::PoolEnd::AtRest;
using OtherConsumer = Shape::channel<OtherBrand>::ConsumerEnd;

[[maybe_unused]] void drain(AtRest& rest, OtherConsumer& consumer) noexcept {
    rest.receive(consumer, ::foundation::effects::testing::test().nondet)
        .match([](int) noexcept {}, [](cc::Drained) noexcept {});
}

}  // namespace

int main() { return 0; }
