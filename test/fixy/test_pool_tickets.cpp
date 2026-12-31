// Tests of the tickets of the calls of a pool (the grains and the tickets of
// others of fixy/concurrent/WorkerPool.h).
//
// Each test builds a state in which a call ends only when a member that the
// map does not name takes a ticket, or when the map names an idle worker.  A
// grain waits for the grains of the other members, and each wait has a
// failure bound with the name of the wait (test/bounded_wait.h).  So a pool
// that leaves a ticket in the mailbox of a busy worker ends the test with that
// name.  The state holds in each schedule: a grain that waits keeps its member
// busy, so the test knows which members are idle.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/concurrent/PoolHost.h>
#include <fixy/concurrent/RangeCall.h>
#include <fixy/concurrent/WorkerPlan.h>
#include <fixy/concurrent/WorkerPool.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/Platform.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Philox.h>
#include <foundation/core/Reduce.h>
#include <foundation/effects/Ctx.h>

#include "../bounded_wait.h"

#include <cstdint>

namespace {

namespace eff = ::foundation::effects;
namespace cc = ::fixy::concurrent;
using ::bounded_wait::wait_for;
using ::foundation::core::Atomic;
using ::foundation::core::GrainId;
using ::foundation::core::GrainPlan;

constexpr ::fixy::TestRunnerCtx kTestRunner{eff::testing::test()};
// The bare tag of Nondet of a read of the member that runs a worker.
constexpr eff::cap::Nondet kSnapshot = eff::testing::test().nondet;

// A context that mints a host.
using PoolCtx =
    eff::Ctx<eff::Bg,
             eff::Row<eff::Effect::Bg, eff::Effect::Alloc, eff::Effect::IO, eff::Effect::Block, eff::Effect::Nondet>>;

// A context that runs on a host.
using RunCtx = eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Block>>;

constexpr std::size_t kMostWorkers = 8;
constexpr std::size_t kSlots = 4;
using Host = cc::PoolHost<kMostWorkers, kSlots>;
using Worker = cc::PoolWorker<kMostWorkers, kSlots>;

// The Box of a host of count seats of a flat plan.
[[nodiscard]] ::fixy::Box<Host> mint_host(cc::WorkerCount count) noexcept {
    return cc::mint_pool_host<kMostWorkers, kSlots>(PoolCtx{eff::testing::bg()}, ::fixy::thread::ThreadOptions{},
                                                    cc::WorkerPlan<kMostWorkers>::flat(count))
        .expect("the test starts each seat of the host");
}

// Waits until the flag holds.
void wait_for_flag(::fixy::TextView what, Atomic<bool> const& flag) noexcept {
    wait_for(what, [&flag]() noexcept { return flag.load_acquire(); });
}

// Runs one grain loop of Grains grains of one unit each with the worker as its
// caller.  A call of at most one grain for each member has one range for each
// grain, so grain 0 runs on the caller while the caller has no other grain.
template <std::size_t Grains, class Body>
void run_grains(Worker& caller, Body const& body) noexcept {
    cc::TaskScope scope{};
    bool const is_complete =
        caller
            .for_each_waiting_grain(kTestRunner, "the grains of a round wait for each other, so each one has a member",
                                    scope, GrainPlan<1>{::fixy::ElementCount{Grains}}, body)
            .is_ok();
    CRUCIBLE_FATAL_INVARIANT(is_complete);
}

// Four callers with calls of three ranges use each of the eight seats: a grain
// ends only when the twelve grains of the round run at the same time, and the
// four callers and the eight seats are twelve members.  A caller starts its
// next round when each call of the round ended.  Else a caller that waits for
// the end of its call could take a grain of the next round, which waits for
// the next call of that caller.
void test_four_callers_use_each_seat() {
    constexpr std::size_t kCallers = 4;
    constexpr std::size_t kRanges = 3;
    constexpr std::uint32_t kRounds = 64;
    ::fixy::Box<Host> const host = mint_host(cc::WorkerCount{kMostWorkers});
    Host const& shared = *host;
    Atomic<std::uint64_t> started{0};
    Atomic<std::uint64_t> ended{0};
    auto const caller = [&shared, &started, &ended](::fixy::thread::BesideIndex /*index*/) noexcept {
        bool const has_ended = shared.run(RunCtx{eff::testing::bg()}, [&started, &ended](Worker& visitor) noexcept {
            for (std::uint32_t round = 0; round < kRounds; ++round) {
                std::uint64_t const expected = std::uint64_t{kCallers * kRanges} * (round + 1);
                run_grains<kRanges>(visitor, [&started, expected](Worker& /*worker*/, GrainId /*grain*/) noexcept {
                    static_cast<void>(started.fetch_add_acq_rel(1));
                    wait_for("the twelve grains of four callers on eight seats at the same time",
                             [&started, expected]() noexcept { return started.load_acquire() >= expected; });
                });
                static_cast<void>(ended.fetch_add_acq_rel(1));
                wait_for("the end of the calls of a round", [&ended, round]() noexcept {
                    return ended.load_acquire() >= std::uint64_t{kCallers} * (round + 1);
                });
            }
            return true;
        });
        CRUCIBLE_FATAL_INVARIANT(has_ended);
    };
    int const joined =
        ::fixy::thread::run_beside_each(PoolCtx{eff::testing::bg()}, ::fixy::thread::ThreadOptions{},
                                        ::fixy::thread::BesideCount<kCallers>::check(kCallers).expect("four callers"),
                                        caller, []() noexcept { return 1; })
            .expect("the test starts the caller threads");
    CRUCIBLE_FATAL_INVARIANT(joined == 1 && started.load_acquire() == kCallers * kRanges * kRounds);
    ::fixy::check::pass(kTestRunner, "  {} callers with {} ranges each run {} rounds on 12 members at a time\n",
                        kCallers, kRanges, kRounds);
}

// The grains of the sums whose bits a taker must keep, in two ranges.
constexpr std::size_t kSumGrains = 64;
using GrainSums = ::fixy::FixedArray<Atomic<std::uint64_t>, kSumGrains>;

// The sum of the 256 doubles of one grain of a Philox stream, in a plain loop.
[[nodiscard]] double grain_sum(GrainId grain) noexcept {
    double sum = 0.0;
    for (std::uint64_t position = 0; position < 256; ++position) {
        ::fixy::Philox4x32::Counter const block = ::fixy::Philox4x32::generate(grain.raw() * 256 + position, 11);
        sum += static_cast<double>(block.at(::foundation::core::index<0>())) * 0x1p-32 - 0.5;
    }
    return sum;
}

// The bits of the sum of the grains in grain order.
[[nodiscard]] std::uint64_t bits_of_sums(GrainSums const& sums) noexcept {
    double total = 0.0;
    for (::fixy::Index<kSumGrains> const at : ::foundation::core::IndexRange<kSumGrains>{}) {
        total += ::fixy::bit_cast<double>(sums.at(at).load_acquire());
    }
    return ::fixy::bit_cast<std::uint64_t>(total);
}

// What a call of two ranges gave: the bits of its sum, and the member that ran
// the first grain of range 1.
struct TwoRangeRun {
    std::uint64_t bits = 0;
    std::uint32_t taker = 0;
};

// Sums the grains in a call of two ranges.  The first grain of range 0 waits
// until another member runs the first grain of range 1.
[[nodiscard]] TwoRangeRun sum_in_two_ranges(Worker& caller) noexcept {
    GrainSums sums{};
    Atomic<bool> has_taker{false};
    Atomic<std::uint32_t> taker{0};
    auto const body = [&sums, &has_taker, &taker](Worker& worker, cc::GrainSpan span) noexcept {
        if (span.first().raw() == 0) wait_for_flag("a taker of the ticket of a busy worker", has_taker);
        if (span.first().raw() == kSumGrains / 2) {
            taker.store_release(worker.index(kSnapshot));
            has_taker.store_release(true);
        }
        for (std::size_t grain = span.first().raw(); grain < span.end().raw(); ++grain) {
            std::uint64_t const bits = ::fixy::bit_cast<std::uint64_t>(grain_sum(GrainId{grain}));
            sums.with_element(::fixy::Index<kSumGrains>::check(grain).expect("a grain of the sum"),
                              [bits](Atomic<std::uint64_t>& slot) noexcept { slot.store_release(bits); });
        }
    };
    cc::TaskScope scope{};
    bool const is_complete = caller
                                 .for_each_waiting_span(kTestRunner, "range 0 waits until another member runs range 1",
                                                        scope, GrainPlan<1>{::fixy::ElementCount{kSumGrains}},
                                                        cc::CallShape{.most_ranges = cc::RangeCount{2}}, body)
                                 .is_ok();
    CRUCIBLE_FATAL_INVARIANT(is_complete);
    return TwoRangeRun{.bits = bits_of_sums(sums), .taker = taker.load_acquire()};
}

// The bits of the sum of the grains on one thread.
[[nodiscard]] std::uint64_t sum_alone() noexcept {
    double total = 0.0;
    for (std::size_t grain = 0; grain < kSumGrains; ++grain)
        total += grain_sum(GrainId{grain});
    return ::fixy::bit_cast<std::uint64_t>(total);
}

// The idle worker takes the ticket of a busy one, and the bits stay the same.
// A first call holds one of the two workers of the host.  A second call of two
// ranges then runs from the caller slot whose map names the held worker: slot
// 0 names worker 0, and slot 1 names worker 1.  So the other worker is the
// only idle member, and it must take the ticket.
void test_an_idle_worker_takes_the_ticket_of_a_busy_one() {
    constexpr std::uint32_t kRounds = 32;
    constexpr std::uint32_t kNoWorker = ~std::uint32_t{0};
    ::fixy::Box<Host> const host = mint_host(cc::WorkerCount{2});
    Host const& shared = *host;
    std::uint64_t const expected = sum_alone();
    for (std::uint32_t round = 0; round < kRounds; ++round) {
        Atomic<std::uint32_t> held{kNoWorker};
        Atomic<bool> is_released{false};
        Atomic<bool> has_kept_the_bits{false};
        auto const grain = [&shared, &held, &is_released, &has_kept_the_bits, expected](Worker& worker,
                                                                                        GrainId at) noexcept {
            if (at.raw() != 0) {
                held.store_release(worker.index(kSnapshot));
                wait_for_flag("the end of the call beside a held worker", is_released);
                return;
            }
            wait_for("the hold of one worker", [&held]() noexcept { return held.load_acquire() != kNoWorker; });
            std::uint32_t const busy = held.load_acquire();
            TwoRangeRun const run = busy == 0 ? sum_in_two_ranges(worker)
                                              : shared.run(RunCtx{eff::testing::bg()}, [](Worker& visitor) noexcept {
                                                    return sum_in_two_ranges(visitor);
                                                });
            has_kept_the_bits.store_release(run.bits == expected && run.taker == 1 - busy);
            is_released.store_release(true);
        };
        bool const has_ended = shared.run(RunCtx{eff::testing::bg()}, [&grain](Worker& caller) noexcept {
            run_grains<2>(caller, grain);
            return true;
        });
        CRUCIBLE_FATAL_INVARIANT(has_ended && has_kept_the_bits.load_acquire());
    }
    ::fixy::check::pass(kTestRunner, "  an idle worker takes the ticket of a busy one with the same bits, {} times\n",
                        kRounds);
}

// A full mailbox sends the ticket of the next call to the next worker of the
// map.  A first call holds the two workers of the host.  Its caller then runs
// two more calls of two ranges, one inside the other, and the map names worker
// 0 for both.  Only one mailbox of a held worker can hold one ticket, so the
// second ticket goes to the mailbox of worker 1.  One held worker then ends,
// and it must run both tickets while the caller waits for them.
void test_a_full_mailbox_sends_the_ticket_on() {
    constexpr std::uint32_t kRounds = 32;
    ::fixy::Box<Host> const host = mint_host(cc::WorkerCount{2});
    for (std::uint32_t round = 0; round < kRounds; ++round) {
        Atomic<std::uint32_t> holds{0};
        Atomic<bool> is_one_released{false};
        Atomic<bool> is_each_released{false};
        Atomic<bool> has_first_run{false};
        Atomic<bool> has_second_run{false};
        auto const second = [&is_one_released, &has_first_run, &has_second_run](Worker& /*worker*/,
                                                                                GrainId at) noexcept {
            if (at.raw() != 0) {
                has_second_run.store_release(true);
                return;
            }
            is_one_released.store_release(true);
            wait_for_flag("the ticket of the mailbox that was empty", has_first_run);
            wait_for_flag("the ticket that a full mailbox refused", has_second_run);
        };
        auto const first = [&has_first_run, &second](Worker& worker, GrainId at) noexcept {
            if (at.raw() != 0) {
                has_first_run.store_release(true);
                return;
            }
            run_grains<2>(worker, second);
        };
        auto const hold = [&holds, &is_one_released, &is_each_released, &first](Worker& worker, GrainId at) noexcept {
            if (at.raw() == 0) {
                wait_for("the hold of both workers", [&holds]() noexcept { return holds.load_acquire() == 2; });
                run_grains<2>(worker, first);
                is_each_released.store_release(true);
                return;
            }
            bool const is_first_hold = holds.fetch_add_acq_rel(1) == 0;
            wait_for_flag("the release of a held worker", is_first_hold ? is_one_released : is_each_released);
        };
        bool const has_ended = host->run(RunCtx{eff::testing::bg()}, [&hold](Worker& caller) noexcept {
            run_grains<3>(caller, hold);
            return true;
        });
        CRUCIBLE_FATAL_INVARIANT(has_ended);
    }
    ::fixy::check::pass(kTestRunner, "  a full mailbox sends a ticket to the next worker, {} times\n", kRounds);
}

// The pauses of a caller that lets each idle member of the host sleep: far more
// than the search of a member before its sleep, and than the spin budget of a
// waiter, kPeerSpin of WorkerPool.h.
constexpr std::uint32_t kParkPauses = std::uint32_t{1} << 20;

void pause_until_members_sleep() noexcept {
    for (std::uint32_t pause = 0; pause < kParkPauses; ++pause)
        CRUCIBLE_SPIN_PAUSE;
}

// A woken worker that finds its own ticket wakes one more worker for the ticket
// that it leaves.  A first call holds each of three workers, because each grain
// keeps its member.  It then releases the other two and not worker 0, and they
// sleep.  The caller then makes two calls, one inside the other.  The first one
// posts to the busy worker 0, which the map of caller slot 0 names, and wakes
// worker 1 for the ticket.  The second one starts at once, long before worker 1
// runs, and finds the mailbox of worker 0 full, so it posts to worker 1.
// Worker 1 finds that ticket first, and the ticket keeps it busy until the
// other ticket runs too.  So worker 2 must wake for the ticket of worker 0.
void test_a_woken_worker_wakes_one_more_for_a_left_ticket() {
    constexpr std::uint32_t kRounds = 16;
    constexpr std::uint32_t kWorkers = 3;
    ::fixy::Box<Host> const host = mint_host(cc::WorkerCount{kWorkers});
    for (std::uint32_t round = 0; round < kRounds; ++round) {
        Atomic<std::uint32_t> holds{0};
        Atomic<bool> are_others_released{false};
        Atomic<bool> is_each_released{false};
        Atomic<std::uint32_t> running{0};
        auto const run_beside_the_other = [&running]() noexcept {
            static_cast<void>(running.fetch_add_acq_rel(1));
            wait_for("two workers that take the ticket of a busy one and a ticket of their own",
                     [&running]() noexcept { return running.load_acquire() == 2; });
        };
        auto const second = [&run_beside_the_other, &running](Worker& /*worker*/, GrainId at) noexcept {
            if (at.raw() != 0) {
                run_beside_the_other();
                return;
            }
            wait_for("the tickets of two calls at the same time",
                     [&running]() noexcept { return running.load_acquire() == 2; });
        };
        auto const first = [&run_beside_the_other, &second](Worker& worker, GrainId at) noexcept {
            if (at.raw() != 0) {
                run_beside_the_other();
                return;
            }
            run_grains<2>(worker, second);
        };
        auto const hold = [&holds, &are_others_released, &is_each_released, &first](Worker& worker,
                                                                                    GrainId at) noexcept {
            if (at.raw() != 0) {
                bool const is_kept = worker.index(kSnapshot) == 0;
                static_cast<void>(holds.fetch_add_acq_rel(1));
                wait_for_flag("the release of a held worker", is_kept ? is_each_released : are_others_released);
                return;
            }
            wait_for("the hold of each worker", [&holds]() noexcept { return holds.load_acquire() == kWorkers; });
            are_others_released.store_release(true);
            pause_until_members_sleep();
            run_grains<2>(worker, first);
            is_each_released.store_release(true);
        };
        bool const has_ended = host->run(RunCtx{eff::testing::bg()}, [&hold](Worker& caller) noexcept {
            run_grains<kWorkers + 1>(caller, hold);
            return true;
        });
        CRUCIBLE_FATAL_INVARIANT(has_ended);
    }
    ::fixy::check::pass(kTestRunner, "  a woken worker wakes one more for a ticket that it leaves, {} times\n",
                        kRounds);
}

// What the first caller of the test below waits for while its worker is held.
enum class HeldWait : std::uint8_t {
    // The caller joins, and the worker runs the stolen half.
    join,
    // The caller runs a call of two ranges, and the worker runs range 1.
    call,
};

// The first caller waits for the one worker of the host, which is held.  A
// second caller makes a call of two ranges, whose ticket the map gives to the
// held worker.  The first caller is the only idle member, so it must take the
// ticket.  It parked before the call when the second caller first pauses.
void run_a_ticket_for_a_waiter(HeldWait wait, std::uint32_t pauses) noexcept {
    ::fixy::Box<Host> const host = mint_host(cc::WorkerCount{1});
    Host const& shared = *host;
    Atomic<bool> is_held{false};
    Atomic<bool> is_released{false};
    auto const hold = [&is_held, &is_released]() noexcept {
        is_held.store_release(true);
        wait_for_flag("the end of the call of the second caller", is_released);
    };
    auto const second_caller = [&shared, &is_held, &is_released, pauses](::fixy::thread::BesideIndex) noexcept {
        wait_for_flag("the hold of the worker of the host", is_held);
        for (std::uint32_t pause = 0; pause < pauses; ++pause)
            CRUCIBLE_SPIN_PAUSE;
        Atomic<bool> has_taker{false};
        bool const has_ended = shared.run(RunCtx{eff::testing::bg()}, [&has_taker](Worker& visitor) noexcept {
            run_grains<2>(visitor, [&has_taker](Worker& /*worker*/, GrainId at) noexcept {
                if (at.raw() == 0) {
                    wait_for_flag("a waiting member that takes the ticket of a busy worker", has_taker);
                } else {
                    has_taker.store_release(true);
                }
            });
            return true;
        });
        CRUCIBLE_FATAL_INVARIANT(has_ended);
        is_released.store_release(true);
    };
    auto const first_caller = [&shared, &is_held, &hold, wait]() noexcept {
        return shared.run(RunCtx{eff::testing::bg()}, [&is_held, &hold, wait](Worker& visitor) noexcept {
            if (wait == HeldWait::join) {
                visitor.join_waiting_halves(
                    kTestRunner, "the first half waits until the second one holds the other worker",
                    [&is_held](Worker& /*worker*/) noexcept { wait_for_flag("the steal of a half", is_held); },
                    [&hold](Worker& /*worker*/) noexcept { hold(); });
            } else {
                run_grains<2>(visitor, [&is_held, &hold](Worker& /*worker*/, GrainId at) noexcept {
                    if (at.raw() == 0) {
                        wait_for_flag("the take of range 1", is_held);
                    } else {
                        hold();
                    }
                });
            }
            return true;
        });
    };
    bool const has_ended =
        ::fixy::thread::run_beside_each(PoolCtx{eff::testing::bg()}, ::fixy::thread::ThreadOptions{},
                                        ::fixy::thread::BesideCount<1>::check(1).expect("one more caller"),
                                        second_caller, first_caller)
            .expect("the test starts the second caller");
    CRUCIBLE_FATAL_INVARIANT(has_ended);
}

void test_a_waiting_member_takes_the_ticket_of_a_busy_worker() {
    for (HeldWait const wait : ::fixy::FixedArray<HeldWait, 2>{HeldWait::join, HeldWait::call}) {
        run_a_ticket_for_a_waiter(wait, 0);
        run_a_ticket_for_a_waiter(wait, kParkPauses);
    }
    ::fixy::check::pass(kTestRunner, "  a joiner and a caller that wait take the ticket of a busy worker\n");
}

}  // namespace

int main() {
    ::fixy::check::pass(kTestRunner, "test_pool_tickets:\n");
    test_four_callers_use_each_seat();
    test_an_idle_worker_takes_the_ticket_of_a_busy_one();
    test_a_full_mailbox_sends_the_ticket_on();
    test_a_woken_worker_wakes_one_more_for_a_left_ticket();
    test_a_waiting_member_takes_the_ticket_of_a_busy_worker();
    ::fixy::check::pass(kTestRunner, "test_pool_tickets: ALL PASSED\n");
    return 0;
}
