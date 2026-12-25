// Negative compile test.  This file must fail to compile.
//
// A thief runs the far half of a join in the loop of its worker, and no exception
// may leave a worker, so a half does not throw.  The join refuses a far half that
// can throw.
//
// Expected diagnostic: no candidate of join, with a note on JoinBody.

#include "../stored_borrow_rig.h"

namespace rig = stored_borrow_rig;

int main() {
    return rig::read_after_pool([](rig::Worker& caller, rig::Cell&) noexcept {
        caller.join([](rig::Worker&) noexcept {}, [](rig::Worker&) {});
    });
}
