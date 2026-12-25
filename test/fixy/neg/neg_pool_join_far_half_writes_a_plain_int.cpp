// Negative compile test.  This file must fail to compile.
//
// The far half of a join runs on a thief while the joiner runs the near half.  A
// far half that writes a plain int of its caller through a reference races the
// joiner, and the join refuses it.
//
// Expected diagnostic: the closure check of join names the capture.

#include "../stored_borrow_rig.h"

namespace rig = stored_borrow_rig;

int main() {
    return rig::read_after_pool([](rig::Worker& caller, rig::Cell&) noexcept {
        int written = 0;
        caller.join([](rig::Worker&) noexcept {}, [&written](rig::Worker&) noexcept { ++written; });
    });
}
