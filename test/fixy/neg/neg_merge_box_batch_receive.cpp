// Negative-compile test.  This file must fail to compile.
//
// The consumer of a merge channel of Boxes asks for a batch in the cells.  A body could copy a cell
// there, and the copy would be a second holder of the object.  So the consumer has no such door for
// Boxes (the channel of Boxes of fixy/concurrent/MergeChannel.h).
//
// Expected diagnostic: no overload of try_receive_batch takes the call.

#include <fixy/Core.h>
#include <fixy/concurrent/MergeChannel.h>
#include <foundation/effects/Ctx.h>

#include <utility>

int main() {
    namespace cc = ::fixy::concurrent;
    using Box = ::fixy::Box<int>;
    using Shape = cc::MergeOf<Box, cc::LaneCells{8}, cc::LaneCount{1}>;
    auto const test = ::foundation::effects::testing::test();
    static_cast<void>(cc::mint_merge<Shape>(
        test.alloc, test.nondet, Shape::producer_count::constant<1>(), [](Box) noexcept {},
        [&test](auto& /*channel*/, auto consumer, auto producers) noexcept {
            static_cast<void>(consumer.try_receive_batch(test.nondet, [](auto /*run*/) noexcept {}));
            static_cast<void>(std::move(consumer).close());
            static_cast<void>(producers.take_last().expect("the channel has one producer").close());
            std::move(producers).expect_empty("the channel has one producer");
        }));
    return 0;
}
