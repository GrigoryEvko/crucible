// Negative-compile test.  This file must fail to compile.
//
// The callable for the rest of a merge channel takes each Box by reference to const.  It would look
// at the Box and not own it, and the object would then end with no word of the caller (the channel
// of Boxes of fixy/concurrent/MergeChannel.h).
//
// Expected diagnostic: the deleted overload of the mint, whose reason names the form of on_rest.

#include <fixy/Core.h>
#include <fixy/concurrent/MergeChannel.h>
#include <foundation/effects/Ctx.h>

#include <utility>

int main() {
    namespace cc = ::fixy::concurrent;
    using Shape = cc::MergeOf<::fixy::Box<int>, cc::LaneCells{8}, cc::LaneCount{1}>;
    auto const test = ::foundation::effects::testing::test();
    cc::mint_merge<Shape>(
        test.alloc, test.nondet, Shape::producer_count::constant<1>(), [](::fixy::Box<int> const& /*box*/) noexcept {},
        [](auto& /*channel*/, auto consumer, auto producers) noexcept {
            static_cast<void>(std::move(consumer).close());
            static_cast<void>(producers.take_last().expect("the channel has one producer").close());
            std::move(producers).expect_empty("the channel has one producer");
        });
    return 0;
}
