// Negative compile test.  This file must fail to compile.
//
// A map of reduce_grains is a named class that could keep a Ref of its own local in a
// mutable cell of its own, and the next grain reads the cell.  The grains call one copy
// of the map as a const object, so the door gives the check the map with const, and the
// check reads the mutable members of it.  The cell is an Atomic, on which another map
// could also wait, so rule 13 of foundation/Closure.h refuses the map before rule 11 does.
// The rules read only the types, so this map keeps nothing.

#include "../stored_borrow_rig.h"

namespace rig = stored_borrow_rig;

struct KeepsNumber {
    mutable rig::Cell kept{rig::Slot{rig::core::none}};
    KeepsNumber() noexcept = default;
    KeepsNumber(KeepsNumber const&) noexcept {}
    int operator()(rig::core::GrainId) const noexcept { return rig::read_number(kept); }
};

int main() {
    return rig::read_after_pool([](rig::Worker& caller, rig::Cell&) noexcept {
        ::fixy::concurrent::TaskScope scope{};
        KeepsNumber const map{};
        auto const combine = [](int first, int second) noexcept { return first + second; };
        static_cast<void>(
            caller.reduce_grains<4>(scope, rig::core::GrainPlan<1>{::fixy::ElementCount{4}}, map, combine).is_ok());
    });
}
