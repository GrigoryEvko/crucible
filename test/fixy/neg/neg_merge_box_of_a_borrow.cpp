// Negative-compile test.  This file must fail to compile.
//
// The object of the Box holds a View.  A producer can end before the consumer receives the Box, so
// the View would name an array of a thread that ended (the channel of Boxes of
// fixy/concurrent/MergeChannel.h).
//
// Expected diagnostic: the constraint of the shape, which names MergeItem.

#include <fixy/Core.h>
#include <fixy/concurrent/MergeChannel.h>

struct Letter final {
    ::fixy::View<int const> text{};
};

int main() {
    namespace cc = ::fixy::concurrent;
    [[maybe_unused]] cc::MergeOf<::fixy::Box<Letter>, cc::LaneCells{8}, cc::LaneCount{1}> shape{};
    return 0;
}
