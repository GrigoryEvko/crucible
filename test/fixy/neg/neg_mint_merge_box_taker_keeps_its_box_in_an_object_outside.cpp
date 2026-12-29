// Negative-compile test.  This file must fail to compile.
//
// The callable for the rest of a merge channel can write a Ref of a Box in an object of its caller.
// Its Box is a parameter, which ends with the call.  So its call for the next Box, or the caller
// after the mint, can read a Box that ended (the channel of Boxes of
// fixy/concurrent/MergeChannel.h).
//
// Expected diagnostic: the deleted overload of the mint, whose reason names the captures of on_rest.

#include <fixy/Core.h>
#include <fixy/concurrent/MergeChannel.h>
#include <foundation/effects/Ctx.h>

#include <utility>

struct LastBrand {};

int main() {
    namespace cc = ::fixy::concurrent;
    using Shape = cc::MergeOf<::fixy::Box<int>, cc::LaneCells{8}, cc::LaneCount{1}>;
    auto const test = ::foundation::effects::testing::test();
    ::fixy::Option<::fixy::Ref<::fixy::Box<int> const, LastBrand>> last = ::fixy::none;
    static_cast<void>(cc::mint_merge<Shape>(
        test.alloc, test.nondet, Shape::producer_count::constant<1>(),
        [&last](::fixy::Box<int> /*box*/) noexcept { last = ::fixy::none; },
        [](auto& /*channel*/, auto consumer, auto producers) noexcept {
            static_cast<void>(std::move(consumer).close());
            static_cast<void>(producers.take_last().expect("the channel has one producer").close());
            std::move(producers).expect_empty("the channel has one producer");
        }));
    return 0;
}
