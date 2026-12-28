// Negative-compile test.  This file must fail to compile.
//
// Two channels have one shape and two brands, as two calls of the mint give them.  The code gives a
// consumer of the first channel to the place of a consumer of the second one.  The brand is a part of
// the type of each end and of each position, so no end fits another channel (the ends of
// fixy/concurrent/BroadcastChannel.h).
//
// Expected diagnostic: no constructor of the consumer of the second channel takes that end.

#include <fixy/concurrent/BroadcastChannel.h>

#include <utility>

struct FirstBrand final {};
struct SecondBrand final {};
using Shape = ::fixy::concurrent::BroadcastOf<int, ::fixy::concurrent::LaneCells{8}, ::fixy::concurrent::LaneCount{2}>;
using FirstConsumer = Shape::channel<FirstBrand>::ConsumerEnd;
using SecondConsumer = Shape::channel<SecondBrand>::ConsumerEnd;

[[maybe_unused]] static void take_the_place(FirstConsumer first) noexcept {
    SecondConsumer second{std::move(first)};
    static_cast<void>(std::move(second).close());
}
