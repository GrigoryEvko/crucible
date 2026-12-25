// Negative compile test.  This file must fail to compile.
//
// A map of reduce_grains is a named class that keeps a Ref of its own local in a
// mutable cell of its own, and the next grain reads it.  The grains call one copy
// of the map as a const object, so the door gives the check the map with const,
// and rule 11 of foundation/Closure.h reads the mutable members of it.

#include "../stored_borrow_rig.h"

namespace rig = stored_borrow_rig;

struct KeepsNumber {
    mutable rig::Cell kept{rig::Slot{rig::core::none}};
    KeepsNumber() noexcept = default;
    KeepsNumber(KeepsNumber const&) noexcept {}
    int operator()(rig::core::GrainId) const noexcept {
        int const before = rig::read_number(kept);
        rig::Number const local{};
        rig::Cell& target = kept;
        target.store_release(rig::core::some(rig::core::to(local)));
        return before;
    }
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
