// Tests of the pool of fixy/concurrent/WorkerPool.h.
//
// Each test runs a pool through run_worker_pool, with the caller as worker 0.
// The join test counts the leaves of a tree of joins and the steals of the
// workers.  The grain tests mark each grain, cancel a loop, and reduce the
// sums of the grains of one Philox stream with 1 to 64 workers: the bits of
// the result are the same for each count.  A pool on the plan of a planted
// host of two packages searches by the rings of its steal order, and its
// reduce gives the same bits.  A reduce whose range 1 a busy worker owns ends
// with the same bits, and loops in the grains of a loop run each cell of
// their grid one time.  A loop holds a small body in the line of its call.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/concurrent/WorkerPlan.h>
#include <fixy/concurrent/WorkerPool.h>
#include <fixy/os/ThreadTasks.h>
#include <fixy/os/Topology.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Philox.h>
#include <foundation/core/Reduce.h>
#include <foundation/effects/Ctx.h>
#include <foundation/os/Errno.h>

#include <cstdint>
#include <type_traits>
#include <utility>

namespace {

namespace eff = ::foundation::effects;
namespace cc = ::fixy::concurrent;
using ::foundation::core::Atomic;

constexpr ::fixy::TestRunnerCtx kTestRunner{eff::testing::test()};
constexpr eff::cap::Nondet kSnapshot = eff::testing::test().nondet;

// A context that runs a pool.
using PoolCtx =
    eff::Ctx<eff::Bg,
             eff::Row<eff::Effect::Bg, eff::Effect::Alloc, eff::Effect::IO, eff::Effect::Block, eff::Effect::Nondet>>;

// The context of a probe of a planted tree: Test, Alloc for the storage of the
// groups and the nodes, and IO and Block for the reads of the files of the
// tree.
using TreeCtx =
    eff::Ctx<eff::Test, eff::Row<eff::Effect::Test, eff::Effect::Alloc, eff::Effect::IO, eff::Effect::Block>>;

constexpr std::size_t kMostWorkers = 64;
using Worker = cc::PoolWorker<kMostWorkers, 0>;

// Runs body with a pool of count workers of a flat plan.
template <class Body>
[[nodiscard]] auto run_pool(std::size_t count, Body&& body) {
    cc::WorkerPlan<kMostWorkers> const plan = cc::WorkerPlan<kMostWorkers>::flat(
        cc::WorkerCount{::fixy::narrow<std::uint32_t>(count).expect("a count of at most 64")});
    return cc::run_worker_pool<kMostWorkers>(PoolCtx{eff::testing::bg()}, ::fixy::thread::ThreadOptions{}, plan,
                                             static_cast<Body&&>(body))
        .expect("the test starts the workers of the pool");
}

// The leaves of the fib tree of n: fib(n) leaves, as the sum of the values of two halves.
[[nodiscard]] std::uint64_t count_fib_leaves(Worker& worker, std::uint32_t n) noexcept {
    if (n < 2) return 1;
    auto const [near, far] = worker.join([n](Worker& left) noexcept { return count_fib_leaves(left, n - 1); },
                                         [n](Worker& right) noexcept { return count_fib_leaves(right, n - 2); });
    return near + far;
}

void test_joins_count_each_leaf() {
    constexpr std::uint32_t kDepth = 24;
    constexpr std::uint64_t kLeaves = 75025;  // fib(25): the leaves are the calls with n < 2
    std::uint64_t const leaves = run_pool(8, [](Worker& caller) noexcept { return count_fib_leaves(caller, kDepth); });
    CRUCIBLE_FATAL_INVARIANT(leaves == kLeaves);
    ::fixy::check::pass(kTestRunner, "  joins over the fib tree of 24 with 8 workers count each of {} leaves\n",
                        kLeaves);
}

void test_each_grain_runs_one_time() {
    constexpr std::size_t kGrains = 5000;
    ::fixy::FixedArray<Atomic<bool>, kGrains> marks{};
    Atomic<std::uint64_t> duplicates{0};
    bool const is_complete = run_pool(8, [&marks, &duplicates](Worker& caller) noexcept {
        cc::TaskScope scope{};
        auto const mark = [&marks, &duplicates](Worker& /*worker*/, ::foundation::core::GrainId grain) noexcept {
            bool const was_marked =
                marks.with_element(::fixy::Index<kGrains>::check(grain.raw()).expect("a grain of the plan"),
                                   [](Atomic<bool>& seen) noexcept { return seen.exchange_acq_rel(true); });
            if (was_marked) static_cast<void>(duplicates.fetch_add_acq_rel(1));
        };
        return caller
            .for_each_waiting_grain(kTestRunner, "a mark of each grain finds a grain that runs two times", scope,
                                    ::foundation::core::GrainPlan<1>{::fixy::ElementCount{kGrains}}, mark)
            .is_ok();
    });
    std::size_t missing = 0;
    for (::fixy::Index<kGrains> const at : ::foundation::core::IndexRange<kGrains>{}) {
        if (!marks.at(at).load_acquire()) ++missing;
    }
    CRUCIBLE_FATAL_INVARIANT(is_complete && missing == 0 && duplicates.load_acquire() == 0);
    ::fixy::check::pass(kTestRunner, "  a loop of {} grains with 8 workers runs each grain one time\n", kGrains);
}

// The sum of the 256 doubles of one grain of a Philox stream, in a plain
// loop, so a sum of grains in another order gives other bits.
[[nodiscard]] double grain_sum(::foundation::core::GrainId grain) noexcept {
    double sum = 0.0;
    for (std::uint64_t position = 0; position < 256; ++position) {
        ::fixy::Philox4x32::Counter const block = ::fixy::Philox4x32::generate(grain.raw() * 256 + position, 7);
        std::uint32_t const word = block.at(::foundation::core::index<0>());
        sum += static_cast<double>(word) * 0x1p-32 - 0.5;
    }
    return sum;
}

constexpr std::size_t kSumGrains = 1500;

// The reduce of the sums of the grains through the caller.
[[nodiscard]] double reduce_grain_sums(Worker& caller) noexcept {
    cc::TaskScope scope{};
    return caller
        .reduce_grains<kSumGrains>(scope, ::foundation::core::GrainPlan<1>{::fixy::ElementCount{kSumGrains}}, grain_sum,
                                   [](double left, double right) noexcept { return left + right; })
        .expect("a loop with no cancel ends")
        .expect("a plan of grains gives a sum");
}

// The bits of the reduce of the sums of the grains on a pool of count workers
// of a flat plan.
[[nodiscard]] std::uint64_t reduce_bits_of_flat_pool(std::size_t count) noexcept {
    return ::fixy::bit_cast<std::uint64_t>(
        run_pool(count, [](Worker& caller) noexcept { return reduce_grain_sums(caller); }));
}

void test_a_reduce_gives_the_same_bits_for_each_worker_count() {
    std::uint64_t const reference = reduce_bits_of_flat_pool(1);
    std::uint64_t mismatches = 0;
    for (std::size_t const count : ::fixy::FixedArray<std::size_t, 6>{1u, 2u, 4u, 8u, 16u, 64u}) {
        for (std::uint32_t run = 0; run < 3; ++run) {
            if (reduce_bits_of_flat_pool(count) != reference) ++mismatches;
        }
    }
    CRUCIBLE_FATAL_INVARIANT(mismatches == 0);
    ::fixy::check::pass(kTestRunner, "  a reduce of {} grains gives the same bits for 1 to 64 workers\n", kSumGrains);
}

// The plan of the planted host of two packages, with the caller as worker 0:
// one worker on each of the four cores, in more than one group.
[[nodiscard]] cc::HostPlan<kMostWorkers> plan_of_two_packages() noexcept {
    TreeCtx const ctx{eff::testing::test()};
    ::fixy::topology::Topology const topology = ::fixy::topology::Topology::probe_tree(ctx, TWO_PACKAGE_SYSFS_ROOT);
    return cc::build_host_plan<kMostWorkers>(
               eff::testing::test().alloc, topology,
               ::fixy::topology::HostTrust::of_declaration(::fixy::topology::SmtDeclaration::trusted),
               cc::PoolCpus::in_mask(::fixy::topology::AffinityMask::range(0, 7)), cc::WorkerCount{kMostWorkers},
               cc::CallerPlace::first_worker)
        .expect("the planted host has four cores");
}

// A pool on the plan of the planted host searches by the rings of its steal
// order.  The joins count each leaf, and a reduce gives the bits of a pool of
// one worker of a flat plan.  The pool does not pin its threads, so the CPUs
// of the planted host need not exist.
void test_a_pool_on_a_plan_of_two_packages() {
    constexpr std::uint64_t kLeaves = 10946;  // fib(21): the leaves of the tree of 20
    cc::HostPlan<kMostWorkers> const plan = plan_of_two_packages();
    ::fixy::View<cc::WorkerPlace const> const places = plan.workers.places();
    bool const has_groups =
        places.size() == 4 && (*places.get(3).expect("the last worker of the plan")).group != cc::PlaceGroup{0};
    CRUCIBLE_FATAL_INVARIANT(has_groups);
    std::uint64_t const reference = reduce_bits_of_flat_pool(1);
    std::uint64_t mismatches = 0;
    for (std::uint32_t run = 0; run < 3; ++run) {
        auto const [leaves, sum] =
            cc::run_worker_pool<kMostWorkers>(
                PoolCtx{eff::testing::bg()}, ::fixy::thread::ThreadOptions{}, plan.workers,
                [](Worker& caller) noexcept {
                    std::uint64_t const counted = count_fib_leaves(caller, 20);
                    return ::fixy::Record<std::uint64_t, double>{counted, reduce_grain_sums(caller)};
                })
                .expect("the test starts the workers of the pool");
        if (leaves != kLeaves || ::fixy::bit_cast<std::uint64_t>(sum) != reference) ++mismatches;
    }
    CRUCIBLE_FATAL_INVARIANT(mismatches == 0);
    ::fixy::check::pass(kTestRunner, "  a pool on the plan of two packages counts each leaf and gives the bits\n");
}

void test_a_cancel_stops_the_grains_that_did_not_start() {
    constexpr std::size_t kGrains = 100000;
    Atomic<std::uint64_t> ran{0};
    bool const was_cancelled = run_pool(4, [&ran](Worker& caller) noexcept {
        cc::TaskScope scope{};
        auto const count = [&ran, &scope](Worker& /*worker*/, ::foundation::core::GrainId grain) noexcept {
            static_cast<void>(ran.fetch_add_acq_rel(1));
            if (grain.raw() == 100) scope.cancel();
        };
        return caller
            .for_each_waiting_grain(kTestRunner, "a grain cancels the scope of its loop, as a second thread could",
                                    scope, ::foundation::core::GrainPlan<1>{::fixy::ElementCount{kGrains}}, count)
            .is_err();
    });
    CRUCIBLE_FATAL_INVARIANT(was_cancelled && ran.load_acquire() < kGrains);
    ::fixy::check::pass(kTestRunner, "  a cancel stops the loop after {} of {} grains\n", ran.load_acquire(), kGrains);
}

// A chain of joins deeper than the deque of a worker: each frame past the
// depth runs both halves inline.  The value counts the halves that ended.
[[nodiscard]] std::uint64_t chain_joins(Worker& worker, std::uint32_t depth) noexcept {
    if (depth == 0) return 1;
    auto const [inner, other] = worker.join([depth](Worker& below) noexcept { return chain_joins(below, depth - 1); },
                                            [](Worker& /*other*/) noexcept { return std::uint64_t{1}; });
    return inner + other;
}

void test_joins_deeper_than_the_deque_end() {
    std::uint64_t const ends = run_pool(4, [](Worker& caller) noexcept { return chain_joins(caller, 200); });
    CRUCIBLE_FATAL_INVARIANT(ends == 201);
    ::fixy::check::pass(kTestRunner, "  a chain of 200 joins, deeper than the deque, ends\n");
}

// A pause far above the time of a steal, so a thief that runs b ends it well
// after the joiner ran a.
void sleep_a_while() noexcept {
    for (std::uint32_t pause = 0; pause < (1U << 20); ++pause)
        CRUCIBLE_SPIN_PAUSE;
}

// The flags of one stolen b: its start and its end.
struct StolenHalf {
    Atomic<bool> has_started{false};
    Atomic<bool> has_ended{false};
};

// The joiner of a join whose b a thief must take: a waits until b started on
// another thread, and b sleeps before it ends.  The join returns only after
// b ended.
[[nodiscard]] bool join_with_a_late_thief(Worker& caller, StolenHalf& half) noexcept {
    caller.join_waiting_halves(
        kTestRunner, "the first half waits until a thief runs the second one",
        [&half](Worker& /*self*/) noexcept {
            while (!half.has_started.load_acquire())
                CRUCIBLE_SPIN_PAUSE;
        },
        [&half](Worker& /*thief*/) noexcept {
            half.has_started.store_release(true);
            sleep_a_while();
            half.has_ended.store_release(true);
        });
    return half.has_ended.load_acquire();
}

// A join whose b no thief takes returns after b ran inline.
void test_a_join_returns_after_its_own_b() {
    // A pool of one worker has no thief.
    std::uint32_t const value = run_pool(1, [](Worker& caller) noexcept {
        auto const [near, far] =
            caller.join([](Worker& /*self*/) noexcept {}, [](Worker& /*self*/) noexcept { return std::uint32_t{7}; });
        static_assert(std::is_same_v<decltype(near), ::foundation::core::Unit const>);
        return far;
    });
    CRUCIBLE_FATAL_INVARIANT(value == 7);
    ::fixy::check::pass(kTestRunner, "  a join returns after b, on the path where no thief took it\n");
}

// A join whose b a thief takes and ends late returns after b ended.
void test_a_join_returns_after_a_late_thief() {
    for (std::uint32_t round = 0; round < 8; ++round) {
        StolenHalf half{};
        bool const has_ended =
            run_pool(4, [&half](Worker& caller) noexcept { return join_with_a_late_thief(caller, half); });
        CRUCIBLE_FATAL_INVARIANT(has_ended);
    }
    ::fixy::check::pass(kTestRunner, "  8 joins return after the late end of a stolen b\n");
}

// The value that far gives on a thief, which ends it well after the first half ran.
template <class Far>
[[nodiscard]] auto take_the_value_of_a_thief(Worker& caller, Far far) noexcept {
    Atomic<bool> has_started{false};
    auto [near, stolen] = caller.join_waiting_halves(
        kTestRunner, "the first half waits until a thief runs the second one",
        [&has_started](Worker& /*self*/) noexcept {
            while (!has_started.load_acquire())
                CRUCIBLE_SPIN_PAUSE;
        },
        [&has_started, far](Worker& /*thief*/) noexcept {
            has_started.store_release(true);
            sleep_a_while();
            return far();
        });
    static_cast<void>(near);
    return std::move(stolen);
}

// The value of a stolen half crosses to the joiner: the owner of a block of the heap of
// the thief, and an error.
void test_the_value_of_a_stolen_half_arrives() {
    using Refused = ::fixy::Result<std::uint64_t, ::foundation::os::Errno>;
    bool const has_arrived = run_pool(4, [](Worker& caller) noexcept {
        for (std::uint64_t round = 0; round < 8; ++round) {
            ::fixy::Box<std::uint64_t> const owned = take_the_value_of_a_thief(caller, [round]() noexcept {
                return ::fixy::mint_box<std::uint64_t>(eff::testing::test().alloc, round);
            });
            bool const is_refused = take_the_value_of_a_thief(caller, []() noexcept {
                                        return Refused{::foundation::core::err(::foundation::os::Errno::enomem)};
                                    }).is_err_and([](::foundation::os::Errno error) noexcept {
                return error == ::foundation::os::Errno::enomem;
            });
            if (*owned != round || !is_refused) return false;
        }
        return true;
    });
    CRUCIBLE_FATAL_INVARIANT(has_arrived);
    ::fixy::check::pass(kTestRunner, "  8 owners and 8 errors arrive from the thieves of their halves\n");
}

// A loop of two grains: grain 0 waits until a thief started grain 1, then
// cancels the scope, and grain 1 sleeps before it ends.  The loop gives
// Cancelled, and it returns only after grain 1 ended.
void test_a_cancelled_loop_returns_after_a_late_thief() {
    for (std::uint32_t round = 0; round < 8; ++round) {
        StolenHalf half{};
        bool const has_waited = run_pool(4, [&half](Worker& caller) noexcept {
            cc::TaskScope scope{};
            auto const grain = [&half, &scope](Worker& /*worker*/, ::foundation::core::GrainId index) noexcept {
                if (index.raw() == 0) {
                    while (!half.has_started.load_acquire())
                        CRUCIBLE_SPIN_PAUSE;
                    scope.cancel();
                    return;
                }
                half.has_started.store_release(true);
                sleep_a_while();
                half.has_ended.store_release(true);
            };
            bool const was_cancelled =
                caller
                    .for_each_waiting_grain(kTestRunner, "grain 0 waits until a thief started grain 1", scope,
                                            ::foundation::core::GrainPlan<1>{::fixy::ElementCount{2}}, grain)
                    .is_err();
            return was_cancelled && half.has_ended.load_acquire();
        });
        CRUCIBLE_FATAL_INVARIANT(has_waited);
    }
    ::fixy::check::pass(kTestRunner, "  8 cancelled loops return after the late end of a stolen grain\n");
}

// A loop whose range a busy worker owns.  The caller joins a with b, and the
// one other worker steals b, which waits for the end of a.  a then runs a
// reduce of two ranges: the map gives range 1 to the busy worker, which never
// takes its ticket.  The caller takes each grain of range 1 from its back and
// takes the ticket back, so the reduce ends, with the bits of a pool of one
// worker.
void test_a_busy_owner_blocks_no_range() {
    std::uint64_t const reference = reduce_bits_of_flat_pool(1);
    for (std::uint32_t round = 0; round < 8; ++round) {
        StolenHalf half{};
        Atomic<std::uint64_t> reduced{0};
        std::uint64_t const bits = run_pool(2, [&half, &reduced](Worker& caller) noexcept {
            caller.join_waiting_halves(
                kTestRunner, "the second half keeps the one other worker busy until the first one ended",
                [&half, &reduced](Worker& self) noexcept {
                    while (!half.has_started.load_acquire())
                        CRUCIBLE_SPIN_PAUSE;
                    reduced.store_release(::fixy::bit_cast<std::uint64_t>(reduce_grain_sums(self)));
                    half.has_ended.store_release(true);
                },
                [&half](Worker& /*busy*/) noexcept {
                    half.has_started.store_release(true);
                    while (!half.has_ended.load_acquire())
                        CRUCIBLE_SPIN_PAUSE;
                });
            return reduced.load_acquire();
        });
        CRUCIBLE_FATAL_INVARIANT(bits == reference);
    }
    ::fixy::check::pass(kTestRunner, "  8 reduces end while the owner of their range 1 is busy, with the same bits\n");
}

// Loops in the grains of a loop: each grain of the outer loop runs a loop of
// its own on the worker of the grain, which posts its tickets at the next
// depth.  Each cell of the grid of the two loops runs one time.
void test_nested_loops_run_each_cell_one_time() {
    constexpr std::size_t kSide = 96;
    constexpr std::size_t kCells = kSide * kSide;
    ::fixy::FixedArray<Atomic<bool>, kCells> marks{};
    Atomic<std::uint64_t> duplicates{0};
    bool const is_complete = run_pool(8, [&marks, &duplicates](Worker& caller) noexcept {
        cc::TaskScope scope{};
        auto const row = [&marks, &duplicates, &scope](Worker& worker, ::foundation::core::GrainId outer) noexcept {
            auto const cell = [&marks, &duplicates, outer](Worker& /*inner*/,
                                                           ::foundation::core::GrainId column) noexcept {
                ::fixy::Index<kCells> const at =
                    ::fixy::Index<kCells>::check(
                        ::fixy::strict_add(::fixy::strict_mul(outer.raw(), kSide), column.raw()))
                        .expect("a cell of the grid");
                bool const was_marked =
                    marks.with_element(at, [](Atomic<bool>& seen) noexcept { return seen.exchange_acq_rel(true); });
                if (was_marked) static_cast<void>(duplicates.fetch_add_acq_rel(1));
            };
            static_cast<void>(worker.for_each_waiting_grain(
                kTestRunner, "a mark of each cell finds a cell that runs two times", scope,
                ::foundation::core::GrainPlan<1>{::fixy::ElementCount{kSide}}, cell));
        };
        return caller
            .for_each_waiting_grain(kTestRunner, "a mark of each cell finds a cell that runs two times", scope,
                                    ::foundation::core::GrainPlan<1>{::fixy::ElementCount{kSide}}, row)
            .is_ok();
    });
    std::size_t missing = 0;
    for (::fixy::Index<kCells> const at : ::foundation::core::IndexRange<kCells>{}) {
        if (!marks.at(at).load_acquire()) ++missing;
    }
    CRUCIBLE_FATAL_INVARIANT(is_complete && missing == 0 && duplicates.load_acquire() == 0);
    ::fixy::check::pass(kTestRunner,
                        "  loops in the {} grains of a loop with 8 workers run each of {} cells one time\n", kSide,
                        kCells);
}

// The spans of a call of at most three ranges tile the grains: each grain
// runs in one span, and no span is empty.
void test_the_spans_of_a_call_tile_its_grains() {
    constexpr std::size_t kGrains = 3000;
    ::fixy::FixedArray<Atomic<bool>, kGrains> marks{};
    Atomic<std::uint64_t> duplicates{0};
    Atomic<std::uint64_t> empty_spans{0};
    bool const is_complete = run_pool(8, [&marks, &duplicates, &empty_spans](Worker& caller) noexcept {
        cc::TaskScope scope{};
        auto const mark = [&marks, &duplicates, &empty_spans](Worker& /*worker*/, cc::GrainSpan span) noexcept {
            if (span.grain_count() == 0) static_cast<void>(empty_spans.fetch_add_acq_rel(1));
            for (std::size_t grain = span.first().raw(); grain < span.end().raw(); ++grain) {
                bool const was_marked =
                    marks.with_element(::fixy::Index<kGrains>::check(grain).expect("a grain of the plan"),
                                       [](Atomic<bool>& seen) noexcept { return seen.exchange_acq_rel(true); });
                if (was_marked) static_cast<void>(duplicates.fetch_add_acq_rel(1));
            }
        };
        return caller
            .for_each_waiting_span(kTestRunner, "a mark of each grain finds a grain that two spans hold", scope,
                                   ::foundation::core::GrainPlan<1>{::fixy::ElementCount{kGrains}},
                                   cc::CallShape{.most_ranges = cc::RangeCount{3}}, mark)
            .is_ok();
    });
    std::size_t missing = 0;
    for (::fixy::Index<kGrains> const at : ::foundation::core::IndexRange<kGrains>{}) {
        if (!marks.at(at).load_acquire()) ++missing;
    }
    CRUCIBLE_FATAL_INVARIANT(is_complete && missing == 0 && duplicates.load_acquire() == 0
                             && empty_spans.load_acquire() == 0);
    ::fixy::check::pass(kTestRunner, "  the spans of a call of three ranges tile each of {} grains one time\n",
                        kGrains);
}

// A body of a grain that counts the grains whose body lies in two cache lines: one of its
// words then starts a line.  It has 48 bytes, which fit the line of a call beside the count of
// the ranges and the scope.  It holds a View, as the body of a loop over a plane does.
struct PlacedGrain final {
    Atomic<std::uint64_t>& splits;
    ::fixy::View<std::uint64_t const> input{};
    ::fixy::FixedArray<std::uint64_t, 3> words{};

    void operator()(Worker& /*worker*/, ::foundation::core::GrainId /*grain*/) const noexcept {
        for (std::uint64_t const& word : words)
            if (::fixy::address_of(::fixy::to(word)).is_aligned<cc::kCallLineBytes>())
                static_cast<void>(splits.fetch_add_acq_rel(1));
    }
};

// The same body 32 bytes after the start of a line, so its object lies in two lines.
struct alignas(cc::kCallLineBytes) ShiftedGrain final {
    ::fixy::FixedArray<std::uint64_t, 4> before{};
    PlacedGrain body;
    ::fixy::FixedArray<std::uint64_t, 6> after{};
};

// A loop holds a small body in the line of its call, wherever the caller keeps the body.  So
// each member reads one line for the count of the ranges, the scope and the body.
void test_a_loop_holds_a_small_body_in_one_line() {
    static_assert(sizeof(PlacedGrain) == 48 && sizeof(ShiftedGrain) == 128);
    Atomic<std::uint64_t> splits{0};
    ShiftedGrain const shifted{.body = PlacedGrain{.splits = splits}};
    bool const is_complete = run_pool(4, [&shifted](Worker& caller) noexcept {
        cc::TaskScope const scope{};
        return caller
            .for_each_waiting_grain(kTestRunner, "each grain counts a body that two lines hold", scope,
                                    ::foundation::core::GrainPlan<1>{::fixy::ElementCount{256}}, shifted.body)
            .is_ok();
    });
    CRUCIBLE_FATAL_INVARIANT(is_complete && splits.load_acquire() == 0);
    ::fixy::check::pass(kTestRunner, "  a loop holds a body of {} bytes in one line\n", sizeof(PlacedGrain));
}

void test_a_pool_of_the_caller_alone() {
    bool const has_counted = run_pool(1, [](Worker& caller) noexcept {
        return count_fib_leaves(caller, 16) == 1597 && caller.index(kSnapshot) == 0;
    });
    CRUCIBLE_FATAL_INVARIANT(has_counted);
    ::fixy::check::pass(kTestRunner, "  a pool of the caller alone runs each join inline\n");
}

// A body that a const call runs can hold a View by value, and a body that writes
// its own state runs too (run_worker_pool).
void test_a_body_holds_a_view_or_a_state() {
    ::fixy::FixedArray<std::uint64_t, 4> const numbers{1u, 2u, 3u, 4u};
    std::uint64_t const sum = run_pool(2, [held = numbers.view()](Worker&) noexcept {
        std::uint64_t total = 0;
        for (std::uint64_t const number : held)
            total += number;
        return total;
    });
    std::uint64_t const count = run_pool(2, [calls = std::uint64_t{0}](Worker&) mutable noexcept { return ++calls; });
    CRUCIBLE_FATAL_INVARIANT(sum == 10 && count == 1);
    ::fixy::check::pass(kTestRunner, "  a body holds a View by value, and a mutable body writes its state\n");
}

// A body that gives nothing runs one time.
void test_a_body_that_gives_nothing() {
    Atomic<std::uint32_t> runs{0};
    run_pool(2, [&runs](Worker&) noexcept { static_cast<void>(runs.fetch_add_acq_rel(1)); });
    CRUCIBLE_FATAL_INVARIANT(runs.load_acquire() == 1);
    ::fixy::check::pass(kTestRunner, "  a body that gives nothing runs one time\n");
}

}  // namespace

int main() {
    ::fixy::check::pass(kTestRunner, "test_worker_pool:\n");
    static_cast<void>(kSnapshot);
    test_a_pool_of_the_caller_alone();
    test_a_body_holds_a_view_or_a_state();
    test_a_body_that_gives_nothing();
    test_a_join_returns_after_its_own_b();
    test_a_join_returns_after_a_late_thief();
    test_the_value_of_a_stolen_half_arrives();
    test_a_cancelled_loop_returns_after_a_late_thief();
    test_joins_count_each_leaf();
    test_each_grain_runs_one_time();
    test_a_reduce_gives_the_same_bits_for_each_worker_count();
    test_a_pool_on_a_plan_of_two_packages();
    test_a_cancel_stops_the_grains_that_did_not_start();
    test_joins_deeper_than_the_deque_end();
    test_a_busy_owner_blocks_no_range();
    test_nested_loops_run_each_cell_one_time();
    test_the_spans_of_a_call_tile_its_grains();
    test_a_loop_holds_a_small_body_in_one_line();
    ::fixy::check::pass(kTestRunner, "test_worker_pool: ALL PASSED\n");
    return 0;
}
