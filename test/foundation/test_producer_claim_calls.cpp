// The doors of ProducerClaim that call a closure of the owner of the claim
// (foundation/effects/Ctx.h).
//
// An owner keeps a fact of the thread that holds the claim, such as its id.  So each door
// calls the closure one time when the claim comes or goes, on the thread of the claim and
// while that thread holds it.  A call that changes no claim calls nothing: a second call of
// the holder, a claim that a different thread holds, and a release with no claim.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/Process.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/core/Atomic.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Effect.h>

#include "../thread_bound_probe.h"

#include <cstdint>

// The id of a claim refuses a brand with internal linkage, so the owner has a named
// namespace.
namespace producer_claim_calls {

// Only the brand builds its claim.
struct Owner {
    ::foundation::effects::host::ProducerClaim<Owner> claim{};
};

}  // namespace producer_claim_calls

namespace {

using ::producer_claim_calls::Owner;

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

using ::fixy::process::ThreadId;

// The calls of one closure: their count, the thread of the last one, and whether the claim
// was held during it.
struct Calls {
    ::fixy::Atomic<std::uint32_t> count{};
    ::fixy::Atomic<ThreadId> thread{ThreadId{0}};
    ::fixy::Atomic<bool> was_held{false};

    void note(Owner const& owner) noexcept {
        static_cast<void>(count.fetch_add_acq_rel(std::uint32_t{1}));
        thread.store_release(::fixy::process::current_thread(kTest));
        was_held.store_release(owner.claim.is_claimable_by_caller() && !is_free_for_others(owner));
    }

    // True when a different thread could take the claim of owner now.
    [[nodiscard]] static bool is_free_for_others(Owner const& owner) noexcept {
        ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
        ::fixy::Atomic<std::uint64_t> address{::crucible::test::address_of_thread_bound(owner)};
        ::fixy::Atomic<bool> is_free{false};
        bool const is_run =
            ::fixy::thread::run_joined(bg, ::fixy::thread::ThreadOptions{}, [&address, &is_free]() noexcept {
                is_free.store_release(::crucible::test::thread_bound_at<Owner const>(address.load_acquire())
                                          .claim.is_claimable_by_caller());
            }).is_ok();
        CRUCIBLE_TEST_ASSERT(kTest, is_run);
        return is_free.load_acquire();
    }

    // True when the closure ran expected times, the last time on the calling thread and
    // while that thread held the claim.
    [[nodiscard]] bool are(std::uint32_t expected) const noexcept {
        return count.load_acquire() == expected && was_held.load_acquire()
            && thread.load_acquire() == ::fixy::process::current_thread(kTest);
    }
};

// A claim through each door calls the closure one time, and a holder that asks again calls
// nothing.  A release calls its closure one time, and a release with no claim calls nothing.
void test_each_door_calls_one_time() {
    Owner owner{};
    Calls claims{};
    Calls releases{};
    auto const on_claim = [&owner, &claims]() noexcept { claims.note(owner); };
    auto const on_release = [&owner, &releases]() noexcept { releases.note(owner); };

    owner.claim.release_claim(on_release);
    CRUCIBLE_TEST_ASSERT(kTest, releases.count.load_acquire() == 0 && "a release with no claim calls nothing");

    CRUCIBLE_TEST_ASSERT(kTest, owner.claim.try_claim(on_claim) && claims.are(1));
    CRUCIBLE_TEST_ASSERT(kTest, owner.claim.try_claim(on_claim) && claims.are(1));
    static_cast<void>(owner.claim.mint_producer_context(on_claim));
    CRUCIBLE_TEST_ASSERT(kTest, claims.are(1) && "the holder calls nothing");

    owner.claim.release_claim(on_release);
    CRUCIBLE_TEST_ASSERT(kTest, releases.are(1) && Calls::is_free_for_others(owner));
    owner.claim.release_claim(on_release);
    CRUCIBLE_TEST_ASSERT(kTest, releases.are(1));

    static_cast<void>(owner.claim.mint_producer_context(on_claim));
    CRUCIBLE_TEST_ASSERT(kTest, claims.are(2) && "a claim after a release is a new claim");
    owner.claim.release_claim();
    CRUCIBLE_TEST_ASSERT(kTest, releases.are(1) && "the plain release knows no closure");
    ::fixy::check::pass(kTest, "  test_each_door_calls_one_time: PASSED\n");
}

// A thread that the claim refuses calls nothing.
void test_a_refused_thread_calls_nothing() {
    Owner owner{};
    CRUCIBLE_TEST_ASSERT(kTest, owner.claim.try_claim());
    ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
    ::fixy::Atomic<std::uint64_t> address{::crucible::test::address_of_thread_bound(owner)};
    ::fixy::Atomic<std::uint32_t> calls{};
    ::fixy::Atomic<bool> is_refused{false};
    bool const is_run =
        ::fixy::thread::run_joined(bg, ::fixy::thread::ThreadOptions{}, [&address, &calls, &is_refused]() noexcept {
            Owner& carried = ::crucible::test::thread_bound_at<Owner>(address.load_acquire());
            is_refused.store_release(!carried.claim.try_claim(
                [&calls]() noexcept { static_cast<void>(calls.fetch_add_acq_rel(std::uint32_t{1})); }));
        }).is_ok();
    CRUCIBLE_TEST_ASSERT(kTest, is_run && is_refused.load_acquire() && calls.load_acquire() == 0);
    ::fixy::check::pass(kTest, "  test_a_refused_thread_calls_nothing: PASSED\n");
}

}  // namespace

int main() {
    ::fixy::report(::fixy::Sink::Out, "test_producer_claim_calls:\n");
    test_each_door_calls_one_time();
    test_a_refused_thread_calls_nothing();
    ::fixy::check::pass(kTest, "test_producer_claim_calls: all PASSED\n");
    return 0;
}
