// The producer thread gate of test_vigil_dispatch: the ring and the cold
// gates admit only the thread that holds the producer claim.

#include "vigil_dispatch.h"

#include <crucible/CKernel.h>
#include <crucible/SchemaTable.h>
#include <crucible/Vigil.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Effect.h>
#include "thread_bound_probe.h"
#include "vigil_harness.h"
#include <thread>

using namespace crucible;

namespace test_vigil_dispatch {

namespace {

// The text of the claim check of a thread that holds no producer claim.
constexpr ::fixy::TextView kNotTheHolder{
    "foundation: fatal invariant failed: outcome != ClaimOutcome::held_by_other_thread"};

}  // namespace

// The recording ring is single-producer. Two threads calling dispatch_op
// claim the same slot and the later write erases the earlier one, with no
// diagnostic and no crash — the trace simply comes out short and wrong. A
// backward pass under a foreign runtime dispatches part of its operations on
// a worker thread of its own, so this is reachable from a first real model
// rather than from a later rewrite.
//
// dispatch_op therefore claims the first thread that reaches it and rejects
// every other one, in every build mode. This proves the rejection happens,
// and the same source runs under the release preset where a contract clause
// would have been compiled out.
//
// The rejection ends the process by design, so each case runs in a child
// through expect_dies of the Check family.  The child builds the Vigil,
// claims it on its first thread, and starts the intruder thread.  The test
// process has no second thread at the fork, so the child may start threads.
void test_second_producer_is_rejected(::fixy::TestRunnerCtx const& test) {
    ::fixy::check::expect_dies(
        test,
        [] noexcept {
            Vigil vigil = mint_vigil(::fixy::InitLoadCtx{::foundation::effects::testing::init()}, {});

            // Claims this thread as the producer.
            auto first = make_op(0, 0);
            static_cast<void>(crucible::test::dispatch_synthetic(vigil, first.entry, first.metas, first.n_metas));

            std::thread intruder([&vigil] {
                auto second = make_op(0, 1);
                (void)crucible::test::dispatch_synthetic(vigil, second.entry, second.metas, second.n_metas);
            });
            intruder.join();
        },
        kNotTheHolder);

    // The same call from the claiming thread keeps working, so the gate is a
    // gate and not a blanket refusal.
    Vigil vigil = mint_vigil(::fixy::InitLoadCtx{::foundation::effects::testing::init()}, {});
    auto d = make_op(0, 0);
    auto r = crucible::test::dispatch_synthetic(vigil, d.entry, d.metas, d.n_metas);
    CRUCIBLE_TEST_ASSERT(test, r.is_record());
    auto again = make_op(0, 1);
    auto r2 = crucible::test::dispatch_synthetic(vigil, again.entry, again.metas, again.n_metas);
    CRUCIBLE_TEST_ASSERT(test, r2.is_record());

    ::fixy::check::pass(test, "  test_second_producer_is_rejected: PASSED\n");
}

// A reference to the producer context can reach another thread, and there
// it passes every type check.  The cold gates therefore also check the
// thread at run time: the mutable view of each table, and the ring and the
// metadata log of the Vigil.  Each one ends the process on a thread that
// does not hold the claim, and admits the thread that holds it.  The claim
// of the Vigil also refuses a second claim from the other thread.
//
// Each refusal runs in its own child: the child builds a Vigil, claims it,
// and calls the gate on an intruder thread with the context of the claim.
template <typename Gate>
void expect_gate_refuses_the_intruder(::fixy::TestRunnerCtx const& test, Gate gate, ::fixy::TextView refusal) {
    ::fixy::check::expect_dies(
        test,
        [gate] noexcept {
            Vigil vigil = mint_vigil(::fixy::InitLoadCtx{::foundation::effects::testing::init()}, {});
            const VigilFgCtx fg = vigil.mint_producer_context();
            std::thread intruder([&vigil, &fg, gate] { gate(vigil, fg); });
            intruder.join();
        },
        refusal);
}

void test_cold_gates_reject_a_context_on_another_thread(::fixy::TestRunnerCtx const& test) {
    constexpr ::fixy::TextView kNotTheBrandThread{
        "foundation: fatal invariant failed: ProducerClaim<Brand>::can_caller_use_brand()"};
    expect_gate_refuses_the_intruder(
        test, [](Vigil& vigil, VigilFgCtx const&) noexcept { static_cast<void>(vigil.mint_producer_context()); },
        kNotTheHolder);
    expect_gate_refuses_the_intruder(
        test,
        [](Vigil&, VigilFgCtx const& fg) noexcept { static_cast<void>(global_schema_table().mint_mutable_view(fg)); },
        kNotTheBrandThread);
    expect_gate_refuses_the_intruder(
        test,
        [](Vigil&, VigilFgCtx const& fg) noexcept {
            static_cast<void>(global_ckernel_table().value()->mint_mutable_view(fg));
        },
        kNotTheBrandThread);

    // The claiming thread passes the same gates.
    Vigil vigil = mint_vigil(::fixy::InitLoadCtx{::foundation::effects::testing::init()}, {});
    const VigilFgCtx fg = vigil.mint_producer_context();
    static_cast<void>(global_schema_table().mint_mutable_view(fg));
    static_cast<void>(global_ckernel_table().value()->mint_mutable_view(fg));

    ::fixy::check::pass(test, "  test_cold_gates_reject_a_context_on_another_thread: PASSED\n");
}

// record_op publishes the heads of the ring and of the log with the proof of
// the record path, and the claim makes the proof only from the context that
// it minted for the calling thread.  An intruder thread gets no context, so it
// gets no proof: the claim ends the process before the record reaches the
// ring.  The claiming thread records with the proof.
void test_second_producer_gets_no_proof(::fixy::TestRunnerCtx const& test) {
    expect_gate_refuses_the_intruder(
        test,
        [](Vigil& vigil, VigilFgCtx const&) noexcept {
            auto second = make_op(0, 1);
            static_cast<void>(crucible::test::record_synthetic(vigil, second.entry, second.metas, second.n_metas));
        },
        kNotTheHolder);

    Vigil vigil = mint_vigil(::fixy::InitLoadCtx{::foundation::effects::testing::init()}, {});
    auto first = make_op(0, 0);
    const bool took = crucible::test::record_synthetic(vigil, first.entry, first.metas, first.n_metas);
    CRUCIBLE_TEST_ASSERT(test, took);

    ::fixy::check::pass(test, "  test_second_producer_gets_no_proof: PASSED\n");
}

// A brand of this test.  Its claim obeys the rule of each brand, and the
// Vigil holds the same claim for its own brand.  Two live claims of this
// brand hold no metadata log, and two live Vigils hold two logs of 176 MB.
struct ClaimBrand {
    ::foundation::effects::host::ProducerClaim<ClaimBrand> claim;
};

// The cold gate of a table asks which thread holds the live claims of the
// brand, so one thread at a time holds them.  A second thread that claims
// another object of the brand while this thread holds a claim ends the
// process.  The two claims run in a child through expect_dies.
void test_second_thread_cannot_claim_the_brand(::fixy::TestRunnerCtx const& test) {
    ::fixy::check::expect_dies(
        test,
        [] noexcept {
            ClaimBrand first;
            static_cast<void>(first.claim.mint_producer_context());

            std::thread other([] {
                ClaimBrand second;
                static_cast<void>(second.claim.mint_producer_context());
            });
            other.join();
        },
        ::fixy::TextView{"foundation: fatal invariant failed: outcome != ClaimOutcome::brand_held_by_other_thread"});

    // The Vigils of the cases above are gone, so another thread claims the
    // brand of the Vigil.
    bool is_later_claim_admitted = false;
    std::thread later_thread([&is_later_claim_admitted] {
        Vigil later = mint_vigil(::fixy::InitLoadCtx{::foundation::effects::testing::init()}, {});
        static_cast<void>(later.mint_producer_context());
        is_later_claim_admitted = later.is_producer_thread();
    });
    later_thread.join();
    CRUCIBLE_TEST_ASSERT(test,
                         is_later_claim_admitted && "no claim of the brand was live, so another thread must claim it");

    ::fixy::check::pass(test, "  test_second_thread_cannot_claim_the_brand: PASSED\n");
}

// Runs body on a thread of its own, and joins the thread before it returns.
template <class Body>
void run_on_another_thread(Body body) noexcept {
    ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
    bool const is_run = ::fixy::thread::run_joined(bg, ::fixy::thread::ThreadOptions{}, std::move(body)).is_ok();
    if (!is_run) ::fixy::fatal("the host did not start the thread of the test");
}

// A claim that its thread gives up (release_claim) leaves the record of the
// brand, so a second thread claims the brand while the first object lives,
// and it claims that object itself too.  The claim and the Vigil belong to
// one owner thread in their types, so the thread doors refuse a body that
// captures them.  The probe of the run-time claim gives the other thread the
// address of each as an integer (test/thread_bound_probe.h).  A release of a claim of another
// thread ends the process, and a release with no claim changes nothing.
void test_released_claim_lets_another_thread_claim(::fixy::TestRunnerCtx const& test) {
    ::fixy::check::expect_dies(
        test,
        [] noexcept {
            ClaimBrand first;
            static_cast<void>(first.claim.mint_producer_context());
            ::fixy::Atomic<std::uint64_t> address{::crucible::test::address_of_thread_bound(first)};
            run_on_another_thread([&address] noexcept {
                ::crucible::test::thread_bound_at<ClaimBrand>(address.load_acquire()).claim.release_claim();
            });
        },
        ::fixy::TextView{"foundation: fatal invariant failed: holder_.load_acquire() == "
                         "::foundation::core::ThreadIdentity::no_thread"});

    ClaimBrand first;
    first.claim.release_claim();
    CRUCIBLE_TEST_ASSERT(test, first.claim.is_claimable_by_caller() && "a release with no claim changes nothing");
    static_cast<void>(first.claim.mint_producer_context());
    first.claim.release_claim();
    bool is_brand_claimed = false;
    bool is_first_claimed = false;
    ::fixy::Atomic<std::uint64_t> first_address{::crucible::test::address_of_thread_bound(first)};
    run_on_another_thread([&first_address, &is_brand_claimed, &is_first_claimed] noexcept {
        ClaimBrand& carried = ::crucible::test::thread_bound_at<ClaimBrand>(first_address.load_acquire());
        ClaimBrand second;
        static_cast<void>(second.claim.mint_producer_context());
        is_brand_claimed = second.claim.is_claimable_by_caller();
        static_cast<void>(carried.claim.mint_producer_context());
        is_first_claimed = carried.claim.is_claimable_by_caller();
        carried.claim.release_claim();
    });
    CRUCIBLE_TEST_ASSERT(test, is_brand_claimed && is_first_claimed && "the released claim leaves the brand free");
    CRUCIBLE_TEST_ASSERT(test, first.claim.is_claimable_by_caller() && "the other thread gave the claim up again");

    // A Vigil gives up its claim in the same way: a thread that did not create
    // it records into it after the release.
    Vigil vigil = mint_vigil(::fixy::InitLoadCtx{::foundation::effects::testing::init()}, {});
    auto op = make_op(0, 0);
    static_cast<void>(crucible::test::dispatch_synthetic(vigil, op.entry, op.metas, op.n_metas));
    vigil.release_producer_claim();
    bool is_recorded = false;
    ::fixy::Atomic<std::uint64_t> vigil_address{::crucible::test::address_of_thread_bound(vigil)};
    run_on_another_thread([&vigil_address, &is_recorded] noexcept {
        Vigil& carried = ::crucible::test::thread_bound_at<Vigil>(vigil_address.load_acquire());
        auto next = make_op(0, 1);
        is_recorded = crucible::test::dispatch_synthetic(carried, next.entry, next.metas, next.n_metas).is_record();
        carried.release_producer_claim();
    });
    CRUCIBLE_TEST_ASSERT(test, is_recorded);

    ::fixy::check::pass(test, "  test_released_claim_lets_another_thread_claim: PASSED\n");
}

// An open nest proves the claim to the dispatch of its op, which checks the
// thread no second time.  So a release of the claim inside a nest ends the
// process, and no nest outlives the claim that it proves.  After the nest
// closes, the release works.
void test_a_release_inside_a_nest_ends_the_process(::fixy::TestRunnerCtx const& test) {
    ::fixy::check::expect_dies(
        test,
        [] noexcept {
            Vigil vigil = mint_vigil(::fixy::InitLoadCtx{::foundation::effects::testing::init()}, {});
            vigil.with_op_nest(
                [](crucible::VigilOpNest const& nest) noexcept { nest.vigil()->release_producer_claim(); });
        },
        ::fixy::TextView{"no nest and no frame of the record stack is open at a release of the producer claim"});

    Vigil vigil = mint_vigil(::fixy::InitLoadCtx{::foundation::effects::testing::init()}, {});
    vigil.with_op_nest([](crucible::VigilOpNest const&) noexcept {});
    vigil.release_producer_claim();
    CRUCIBLE_TEST_ASSERT(test, vigil.try_claim_producer());

    ::fixy::check::pass(test, "  test_a_release_inside_a_nest_ends_the_process: PASSED\n");
}

// The fallible claim gives false where mint_producer_context ends the
// process, and it changes nothing then.  A second thread gets false for the
// claim that this thread holds, and for a new object of the brand while this
// thread holds a live claim.  After the release, the second thread claims.
// The Vigil gives the same answers through try_claim_producer.
void test_try_claim_refuses_a_wrong_thread(::fixy::TestRunnerCtx const& test) {
    ClaimBrand first;
    CRUCIBLE_TEST_ASSERT(test, first.claim.try_claim() && "a free claim goes to the caller");
    CRUCIBLE_TEST_ASSERT(test, first.claim.try_claim() && "the holder claims again");
    bool is_held_claim_refused = false;
    bool is_brand_refused = false;
    bool is_claim_kept = false;
    ::fixy::Atomic<std::uint64_t> first_address{::crucible::test::address_of_thread_bound(first)};
    run_on_another_thread([&first_address, &is_held_claim_refused, &is_brand_refused, &is_claim_kept] noexcept {
        ClaimBrand& carried = ::crucible::test::thread_bound_at<ClaimBrand>(first_address.load_acquire());
        is_held_claim_refused = !carried.claim.try_claim();
        is_claim_kept = !carried.claim.is_claimable_by_caller();
        ClaimBrand second;
        is_brand_refused = !second.claim.try_claim();
    });
    CRUCIBLE_TEST_ASSERT(test, is_held_claim_refused && is_claim_kept && "a claim of this thread refuses another");
    CRUCIBLE_TEST_ASSERT(test, is_brand_refused && "a live claim of the brand refuses a claim on another thread");
    CRUCIBLE_TEST_ASSERT(test, first.claim.is_claimable_by_caller() && "a refused claim changes nothing");

    first.claim.release_claim();
    bool is_released_claim_taken = false;
    run_on_another_thread([&first_address, &is_released_claim_taken] noexcept {
        ClaimBrand& carried = ::crucible::test::thread_bound_at<ClaimBrand>(first_address.load_acquire());
        is_released_claim_taken = carried.claim.try_claim();
        carried.claim.release_claim();
    });
    CRUCIBLE_TEST_ASSERT(test, is_released_claim_taken && "a released claim goes to the next caller");

    Vigil vigil = mint_vigil(::fixy::InitLoadCtx{::foundation::effects::testing::init()}, {});
    CRUCIBLE_TEST_ASSERT(test, vigil.try_claim_producer() && "a new Vigil goes to the caller");
    bool is_vigil_refused = false;
    ::fixy::Atomic<std::uint64_t> vigil_address{::crucible::test::address_of_thread_bound(vigil)};
    run_on_another_thread([&vigil_address, &is_vigil_refused] noexcept {
        is_vigil_refused = !::crucible::test::thread_bound_at<Vigil>(vigil_address.load_acquire()).try_claim_producer();
    });
    CRUCIBLE_TEST_ASSERT(test, is_vigil_refused && "the claim of the Vigil refuses another thread");
    auto op = make_op(0, 0);
    const DispatchResult recorded = crucible::test::dispatch_synthetic(vigil, op.entry, op.metas, op.n_metas);
    CRUCIBLE_TEST_ASSERT(test, recorded.is_record());

    ::fixy::check::pass(test, "  test_try_claim_refuses_a_wrong_thread: PASSED\n");
}

}  // namespace test_vigil_dispatch
