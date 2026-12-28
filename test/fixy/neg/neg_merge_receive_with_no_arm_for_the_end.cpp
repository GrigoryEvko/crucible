// Negative-compile test.  This file must fail to compile.
//
// The match of a receive has an arm for an item and one arm for each other answer.  The code then
// cannot tell an empty ring from the end of the stream, so its loop never ends.  Received has an arm
// for each of the three cases (fixy/concurrent/ChannelEnd.h).
//
// Expected diagnostic: no match of a sum of three alternatives takes two arms.

#include <fixy/concurrent/MergeChannel.h>
#include <foundation/effects/Ctx.h>

int main() {
    namespace cc = ::fixy::concurrent;
    cc::Received<int> const received{cc::RingEmpty{}};
    return received.match([](int item) noexcept { return item; }, [](auto) noexcept { return 0; });
}
