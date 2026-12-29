// Negative-compile test.  This file must fail to compile.
//
// The taker of the rest can drop a Box that no receive took, and the drop ends its object.  The
// end of a linear object would lose the object with no consume, so a merge channel moves no Box of
// a linear object (the channel of Boxes of fixy/concurrent/MergeChannel.h).  A Hole is linear.
//
// Expected diagnostic: the constraint of the shape, which names MergeItem.

#include <fixy/concurrent/MergeChannel.h>

#include <foundation/core/Ref.h>

int main() {
    namespace cc = ::fixy::concurrent;
    using Hole = ::foundation::core::Hole<8, 8>;
    [[maybe_unused]] cc::MergeOf<::foundation::core::Box<Hole>, cc::LaneCells{8}, cc::LaneCount{1}> shape{};
    return 0;
}
