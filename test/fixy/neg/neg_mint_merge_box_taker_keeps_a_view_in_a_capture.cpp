// Negative-compile test.  This file must fail to compile.
//
// The callable for the rest of a merge channel holds a View by value, and its call is not const.
// The channel calls it one time for each Box that is left.  So it can store a View of its own local
// in the capture, and its call for the next Box reads it after the local ended (the channel of
// Boxes of fixy/concurrent/MergeChannel.h).
//
// Expected diagnostic: the deleted overload of the mint, whose reason names the captures of on_rest.

#include <fixy/Core.h>
#include <fixy/concurrent/MergeChannel.h>
#include <foundation/effects/Ctx.h>

#include <utility>

int main() {
    namespace cc = ::fixy::concurrent;
    using Shape = cc::MergeOf<::fixy::Box<int>, cc::LaneCells{8}, cc::LaneCount{1}>;
    auto const test = ::foundation::effects::testing::test();
    static_cast<void>(cc::mint_merge<Shape>(
        test.alloc, test.nondet, Shape::producer_count::constant<1>(),
        [kept = ::fixy::View<int const>{}](::fixy::Box<int> /*box*/) mutable noexcept {
            kept = ::fixy::View<int const>{};
        },
        [](auto& /*channel*/, auto consumer, auto producers) noexcept {
            static_cast<void>(std::move(consumer).close());
            static_cast<void>(producers.take_last().expect("the channel has one producer").close());
            std::move(producers).expect_empty("the channel has one producer");
        }));
    return 0;
}
