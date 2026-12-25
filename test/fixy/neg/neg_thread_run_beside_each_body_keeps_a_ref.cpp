// Negative compile test.  This file must fail to compile.
//
// The threads of run_beside_each call one object.  Its mutable member keeps a Ref
// of a local of one thread, and a second thread reads the Ref when the frame of
// the first one has ended.  Two threads can share the cell and the count, so no
// race rule refuses them.  The door gives the check the body with const, and rule
// 11 of foundation/Closure.h refuses the member.

#include <foundation/Platform.h>

#include "../stored_borrow_rig.h"

namespace rig = stored_borrow_rig;

struct Count {
    using brand_type = rig::NumberBrand;
    rig::core::Atomic<int> value{7};
};
using CountLoan = rig::core::Ref<Count const, rig::NumberBrand>;
using CountSlot = rig::core::Option<CountLoan>;

struct KeepsCount {
    rig::core::Atomic<int>& has_ended;
    rig::core::Atomic<int>& sum;
    mutable rig::core::Atomic<CountSlot> kept{CountSlot{rig::core::none}};

    KeepsCount(rig::core::Atomic<int>& flag, rig::core::Atomic<int>& total) noexcept : has_ended{flag}, sum{total} {}
    KeepsCount(KeepsCount const& other) noexcept : has_ended{other.has_ended}, sum{other.sum} {}

    void keep() const noexcept {
        Count const local{};
        auto& target = kept;
        target.store_release(rig::core::some(rig::core::to(local)));
    }
    void operator()(::fixy::thread::BesideIndex index) const noexcept {
        if (index.raw() == 0) {
            keep();
            has_ended.store_release(1);
            return;
        }
        while (has_ended.load_acquire() == 0)
            CRUCIBLE_SPIN_PAUSE;
        sum.store_release(kept.load_acquire().match(
            [](CountLoan count) noexcept { return count->value.load_acquire(); }, []() noexcept { return 0; }));
    }
};

int main() {
    rig::LoopCtx const ctx{rig::eff::testing::bg()};
    rig::core::Atomic<int> has_ended{0};
    rig::core::Atomic<int> sum{0};
    KeepsCount const body{has_ended, sum};
    static_cast<void>(::fixy::thread::run_beside_each(
        ctx, ::fixy::thread::ThreadOptions{},
        ::fixy::thread::BesideCount<2>::check(2).expect("two threads fit the bound"), body, []() noexcept {}));
    return sum.load_acquire();
}
