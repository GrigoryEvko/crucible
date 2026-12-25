// Negative compile test.  This file must fail to compile.
//
// A named body of for_each_grain keeps a Ref of its own local in a mutable cell
// of its own.  The pool calls the body through a const reference, so the caller
// still has the object and reads the cell after the loop.  Rule 11 of
// foundation/Closure.h reads the mutable members of such a body.

#include "../stored_borrow_rig.h"

namespace rig = stored_borrow_rig;

struct KeepsNumber {
    mutable rig::Cell kept{rig::Slot{rig::core::none}};
    void operator()(rig::Worker&, rig::core::GrainId) const noexcept {
        rig::Number const local{};
        rig::Cell& target = kept;
        target.store_release(rig::core::some(rig::core::to(local)));
    }
};

int main() {
    return rig::read_after_pool([](rig::Worker& caller, rig::Cell& cell) noexcept {
        ::fixy::concurrent::TaskScope scope{};
        KeepsNumber const grain{};
        static_cast<void>(
            caller.for_each_grain(scope, rig::core::GrainPlan<1>{::fixy::ElementCount{4}}, grain).is_ok());
        cell.store_release(grain.kept.load_acquire());
    });
}
