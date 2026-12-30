// Negative compile test.  This file must fail to compile.
//
// The far half of a join gives back a Ref.  A thief runs the half, and no type tells whose
// object the Ref names.  A Ref of a local of the half would name the frame of the thief,
// which ended before the joiner reads the value.  So the value of a half holds no borrow,
// and such a half fails JoinBody.

#include "../stored_borrow_rig.h"

namespace rig = stored_borrow_rig;

int main() {
    return rig::read_after_pool([](rig::Worker& caller, rig::Cell&) noexcept {
        rig::Number const number{};
        static_cast<void>(caller.join([](rig::Worker&) noexcept {},
                                      [&number](rig::Worker&) noexcept { return rig::Loan{rig::core::to(number)}; }));
    });
}
