// Negative-compile test.  This file must fail to compile.
//
// The mint of a merge channel of Boxes says nothing about a Box that nobody received.  The consumer
// here closes with a Box in the lane, so that Box would end in silence (the channel of Boxes of
// fixy/concurrent/MergeChannel.h).
//
// Expected diagnostic: the deleted overload of the mint, whose reason names the form with on_rest.

#include <fixy/Core.h>
#include <fixy/concurrent/MergeChannel.h>
#include <foundation/effects/Ctx.h>

#include <utility>

int main() {
    namespace cc = ::fixy::concurrent;
    using Shape = cc::MergeOf<::fixy::Box<int>, cc::LaneCells{8}, cc::LaneCount{1}>;
    auto const alloc = ::foundation::effects::testing::test().alloc;
    cc::mint_merge<Shape>(alloc, Shape::producer_count::constant<1>(),
                          [alloc](auto& /*channel*/, auto consumer, auto producers) noexcept {
                              auto producer = producers.take_last().expect("the channel has one producer");
                              static_cast<void>(producer.try_push(::fixy::mint_box<int>(alloc, 1)));
                              static_cast<void>(std::move(consumer).close());
                              static_cast<void>(std::move(producer).close());
                              std::move(producers).expect_empty("the channel has one producer");
                          });
    return 0;
}
