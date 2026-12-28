// A pool takes back each lease one time, and only a lease of its own
// (the lease of foundation/permissions/SharedPermission.h).
//
// A lease holds the Identity of its pool as a right of one holder, and the
// deposit takes the lease into a local.  So the name of a lease that a door
// took holds no Identity, and a second deposit of that name ends the
// process.  The rule use-after-move refuses the plain shape, a second
// std::move of one name.  It has four known misses.  The loan check of the
// plugin refuses two of them, a use through a Ref and a use through a
// reference that a call gives, and two fixtures hold that
// (neg_share_pool_deposit_through_a_ref_after_a_move and
// neg_share_pool_deposit_through_a_returned_reference_after_a_move).  The
// two others run here: a callee that takes the lease by reference, which
// compiles, and a try_ function that takes the lease by value, which the kind
// moved-use of the rule view-escape refuses, so it stands in a PROBE region.
// Each one has a second upgrade between the two deposits.  A deposit that passed would
// clear the bit of the second lease, and the pool would then lend a share
// beside a live exclusive.
//
// A pool that a frame builds at the place of an ended pool is the third case.
// It has an Identity of its own, so the lease of the ended pool does not fit
// it, also when the two pools have one address.  ASan moves a frame, so in
// the default build the two pools of this test have two addresses.
//
// Each attack runs in a child process through expect_dies of the Check
// family.  The control gives a lease back through a callee one time.

#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/Quarantine.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Text.h>
#include <foundation/effects/Effect.h>
#include <foundation/permissions/Permission.h>
#include <foundation/permissions/SharedPermission.h>

#include <utility>

namespace {
namespace fp = ::foundation::permissions;

struct Region {
    using permission_row = ::foundation::effects::Row<>;
};

// One mint site, so each call gives one type, and each pool of a root of it
// is one type.
[[nodiscard]] auto mint_region() noexcept { return fp::mint_permission_root<Region>(); }

// A callee that gives a lease back through a reference.  The call names no
// move, so the name of the caller stays live for the rule.
template <class Pool, class Lease>
void give_back(Pool& pool, Lease& lease) {
    pool.deposit_exclusive(std::move(lease));
}

// A try_ function that takes the lease by value.  It gives the lease back,
// and it reports no success, as a step after the deposit can.
template <class Pool, class Lease>
[[nodiscard]] bool try_give_back(Pool& pool, Lease lease) {
    pool.deposit_exclusive(std::move(lease));
    return false;
}

// The callee gives the same name back two times.
void deposit_through_a_callee_two_times() {
    ::fixy::TestRunnerCtx const test{::foundation::effects::testing::test()};
    fp::SharedPermissionPool pool{mint_region()};
    auto lease = pool.try_upgrade(test).expect("an idle pool gives its exclusive");
    give_back(pool, lease);
    auto second = pool.try_upgrade(test).expect("the pool took its exclusive back");
    give_back(pool, lease);
    pool.deposit_exclusive(std::move(second));
}

// A try_ function took the lease, and the branch of no success gives it back
// again.
void deposit_after_a_try_that_took_the_lease() {
    ::fixy::TestRunnerCtx const test{::foundation::effects::testing::test()};
    fp::SharedPermissionPool pool{mint_region()};
    auto lease = pool.try_upgrade(test).expect("an idle pool gives its exclusive");
    if (!try_give_back(pool, std::move(lease))) {
        auto second = pool.try_upgrade(test).expect("the pool took its exclusive back");
        CRUCIBLE_I_KNOW_WHAT_IM_DOING("PROBE[second-deposit-lease](moved-use): a second deposit of a lease that a try_ function took ends the process")
        pool.deposit_exclusive(std::move(lease));
        CRUCIBLE_END_I_KNOW_WHAT_IM_DOING
        pool.deposit_exclusive(std::move(second));
    }
}

// One function builds the pool of each turn in its own frame, so two calls
// from one caller can build the two pools at one place, which an address
// word cannot tell apart.  With no lease in, the turn gives the lease of its
// pool out, and the pool ends with its lease out.  With a lease in, the turn
// gives that lease to its own pool while the own lease of the pool is out.
[[nodiscard]] ::foundation::core::Option<fp::ExclusiveLease<Region, decltype(mint_region())::brand_type>>
run_pool_turn(::foundation::core::Option<fp::ExclusiveLease<Region, decltype(mint_region())::brand_type>> earlier) {
    using LeaseSlot = decltype(earlier);
    ::fixy::TestRunnerCtx const test{::foundation::effects::testing::test()};
    fp::SharedPermissionPool pool{mint_region()};
    auto own = pool.try_upgrade(test).expect("an idle pool gives its exclusive");
    if (!earlier.is_some()) {
        return LeaseSlot::some(std::move(own));
    }
    pool.deposit_exclusive(std::move(earlier).expect("the second turn holds the lease of the first"));
    pool.deposit_exclusive(std::move(own));
    return LeaseSlot{::foundation::core::none};
}

// The lease of an ended pool goes into a pool at its place.
void deposit_the_lease_of_an_ended_pool() {
    auto first = run_pool_turn(::foundation::core::none);
    run_pool_turn(std::move(first)).expect_none("the second turn gives no lease out");
}

// The control: a callee gives the lease back one time.  The name of the caller
// then holds no Identity, a second upgrade gives a lease of the pool, and the
// pool lends again after its deposit.
[[nodiscard]] bool give_back_one_time() {
    ::fixy::TestRunnerCtx const test{::foundation::effects::testing::test()};
    fp::SharedPermissionPool pool{mint_region()};
    auto lease = pool.try_upgrade(test).expect("an idle pool gives its exclusive");
    give_back(pool, lease);
    bool const is_name_spent = !lease.is_lease_of(pool);
    auto second = pool.try_upgrade(test).expect("the pool took its exclusive back");
    bool const is_second_of_pool = second.is_lease_of(pool);
    pool.deposit_exclusive(std::move(second));
    return is_name_spent && is_second_of_pool && !pool.is_exclusive_out() && pool.lend(test).is_some();
}

}  // namespace

int main() {
    ::fixy::TestRunnerCtx const test{::foundation::effects::testing::test()};
    constexpr ::foundation::core::TextView kRefusal{
        "a SharedPermissionPool took a lease that does not hold its identity"};
    ::fixy::check::expect_dies(test, deposit_through_a_callee_two_times, kRefusal);
    ::fixy::check::expect_dies(test, deposit_after_a_try_that_took_the_lease, kRefusal);
    ::fixy::check::expect_dies(test, deposit_the_lease_of_an_ended_pool, kRefusal);
    CRUCIBLE_TEST_ASSERT(test, give_back_one_time());
    ::fixy::check::pass(test, "test_share_pool_spent_lease_aborts: refused\n");
    return 0;
}
