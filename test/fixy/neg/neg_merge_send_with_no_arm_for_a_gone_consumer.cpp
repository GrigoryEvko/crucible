// Negative-compile test.  This file must fail to compile.
//
// The match of a send has an arm for a taken item and one for each other answer.  The code then
// cannot tell a full lane from a consumer that is gone, so its loop never ends.  Sent has an arm
// for each of the three cases (fixy/concurrent/ChannelEnd.h).
//
// Expected diagnostic: no match of a sum of three alternatives takes two arms.

#include <fixy/concurrent/MergeChannel.h>

int main() {
    namespace cc = ::fixy::concurrent;
    cc::Sent<cc::ItemTaken> const sent{cc::LaneFull{}};
    return sent.match([](cc::ItemTaken) noexcept { return 1; }, [](auto) noexcept { return 0; });
}
