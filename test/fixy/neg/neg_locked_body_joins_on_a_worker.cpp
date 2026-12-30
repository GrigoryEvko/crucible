// Negative compile test.  This file must fail to compile.
//
// The body under a lock of foundation/Locked.h joins two halves on a worker of a pool.  The
// joiner can sleep in the section while each other holder spins.  It can also help with a
// job of another caller that takes the same lock, and the holder check then ends the
// process.  So a worker states parks_its_caller{}, and LockBody refuses the body.

#include <foundation/Locked.h>

#include "../stored_borrow_rig.h"

namespace rig = stored_borrow_rig;

int main() {
    return rig::read_after_pool([](rig::Worker& caller, rig::Cell&) noexcept {
        ::foundation::Locked<int> count{};
        static_cast<void>(count.try_with([&caller](int& value) noexcept {
            caller.join([](rig::Worker&) noexcept {}, [](rig::Worker&) noexcept {});
            ++value;
        }));
    });
}
