// Negative compile test.  This file must fail to compile.
//
// The near half of a join waits for a word of a member class of a class family, and the far
// half writes it.  Each half borrows only the base of the family, which holds no word.  In a
// pool of one worker the far half never starts, so the join would never end.  The base
// answers for each member class, so the join refuses both halves.

#include <foundation/Platform.h>

#include "../class_family_rig.h"
#include "../stored_borrow_rig.h"

namespace family = class_family_rig;
namespace rig = stored_borrow_rig;

int main() {
    auto const join_two_halves = [](rig::Worker& caller, family::Shape<family::Flagged> const& shape) noexcept {
        caller.join(
            [&shape](rig::Worker&) noexcept {
                while (::foundation::core::expect_member<family::Flagged>(shape)->started.load_acquire() == 0)
                    CRUCIBLE_SPIN_PAUSE;
            },
            [&shape](rig::Worker&) noexcept {
                ::foundation::core::expect_member<family::Flagged>(shape)->started.store_release(1);
            });
    };
    static_cast<void>(join_two_halves);
    return 0;
}
