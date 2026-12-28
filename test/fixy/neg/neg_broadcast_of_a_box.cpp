// Negative-compile test.  This file must fail to compile.
//
// The item of a broadcast channel is a Box.  Each consumer would get the one owner of the object, and
// each of them would end it (the items of fixy/concurrent/BroadcastChannel.h).
//
// Expected diagnostic: the constraint of the shape, which names BroadcastValue.

#include <fixy/Core.h>
#include <fixy/concurrent/BroadcastChannel.h>

int main() {
    namespace cc = ::fixy::concurrent;
    [[maybe_unused]] cc::BroadcastOf<::fixy::Box<int>, cc::LaneCells{8}, cc::LaneCount{2}> shape{};
    return 0;
}
