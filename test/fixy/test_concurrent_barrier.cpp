// Tests of the tree barrier and the central barrier of
// fixy/concurrent/Barrier.h and of the count latch of
// fixy/concurrent/CountLatch.h.  The runs and the shapes are those of
// slot_rig.h.
//
// Each run of many threads counts the writes of each participant before an
// episode and reads the count after it: a barrier that lets one participant
// pass early reads a count other than the full one.  The shapes hold one
// group, groups of uneven sizes, and more groups than one level of the tree
// over the groups holds.  Each primitive runs with a short spin and with no spin
// (SpinFor of fixy/concurrent/EventCount.h), so the parks and the wakes run too.
// The tsan preset runs the same binary.
//
// Spinners on one word
//   ThreadSanitizer guards the atomics of one address with a lock that many
//   spinning readers can hold against the one writer.  A run of the central
//   barrier with 24 spinners on its one release word stopped under tsan, with
//   the last arrival in its store.  So the central barrier spins only in a
//   run of 4 participants, and parks at once in the runs of more.  The tree
//   spreads its spinners over the words of its groups and of its leaders.
//
// Planted defects
//   Each stress test also runs against a planted defect, and it must see the
//   defect: a barrier that lets one participant through early, and a latch
//   that opens one arrival short.  The plant gives the primitive
//   one participant less than the threads of the run, and the extra thread
//   writes as a participant does but never waits.  The extra writer of a latch
//   run is the slow one, so the short latch opens before its write.  A latch
//   run that misses the defect runs again with the next seed, up to
//   kPlantSeedsMost seeds.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/concurrent/Barrier.h>
#include <fixy/concurrent/CountLatch.h>
#include <fixy/concurrent/EventCount.h>
#include <fixy/os/Process.h>
#include <fixy/os/ThreadTasks.h>

#include <foundation/Platform.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Philox.h>
#include <foundation/effects/Ctx.h>

#include <cstdint>
#include <utility>

#include "slot_rig.h"

namespace {

using namespace ::slot_rig;

namespace c = ::fixy::concurrent;
using ::foundation::core::Atomic;

constexpr ::fixy::TestRunnerCtx kTest{eff::testing::test()};

constexpr std::uint64_t kPlantSeedsMost = 64;
// The extra pauses of the planted slow writer of a latch run.
constexpr std::uint32_t kSlowWriterPauses = 1U << 16;

// A word of the Philox stream of a seed at a position.
[[nodiscard]] std::uint32_t delay_word(std::uint64_t seed, std::uint64_t position) noexcept {
    ::fixy::Philox4x32::Counter const block = ::fixy::Philox4x32::generate(position, seed);
    return block.at(::foundation::core::index<0>());
}

// ── Tree barrier and central barrier ─────────────────────────────────────

// The form of a barrier.
enum class Form : std::uint8_t {
    tree,
    central,
};

// Runs the body in the scope of a barrier of the form.
template <Form Kind, class Policy, class Body>
void with_barrier(Sizes const& shape, Body const& body) noexcept {
    if constexpr (Kind == Form::tree) {
        static_cast<void>(c::mint_tree_barrier<Policy, kMaxThreads>(shape.view(), body));
    } else {
        static_cast<void>(c::mint_central_barrier<Policy, kMaxThreads>(shape.view(), body));
    }
}

// Each participant adds one to the count before the first episode of a
// round, and each reads the full count after it.  The second episode keeps
// the adds of the next round after each read of this one.  The last round has
// one episode, which ends the seat and waits as each other one does.  Gives
// true when a read saw a count other than the full one.
template <Form Kind, class Policy>
[[nodiscard]] bool run_barrier(Sizes const& shape, Plant plant) noexcept {
    Sizes const slots = shape_for(shape, plant);
    std::uint32_t const threads = shape.total;
    std::uint32_t const slot_count = slots.total;
    Atomic<std::uint32_t> count{0};
    Atomic<bool> has_failed{false};
    WorkerCtx const ctx{eff::testing::bg()};
    with_barrier<Kind, Policy>(slots, [&count, &has_failed, &ctx, threads, slot_count](auto& barrier,
                                                                                       auto seats) noexcept {
        CRUCIBLE_TEST_ASSERT(kTest, barrier.participants() == slot_count && seats.size() == slot_count);
        auto participant = [&count, &has_failed, threads](::fixy::thread::BesideIndex index, auto seat,
                                                          auto const& own_ctx) noexcept {
            CRUCIBLE_TEST_ASSERT(kTest, seat.slot().raw() == index.raw());
            for (std::uint32_t round = 1; round <= kRounds; ++round) {
                static_cast<void>(count.fetch_add_acq_rel(1));
                seat.arrive_and_wait(own_ctx);
                if (count.load_acquire() != round * threads) has_failed.store_release(true);
                seat.arrive_and_wait(own_ctx);
            }
            if (seat.episodes() != 2 * kRounds) has_failed.store_release(true);
            static_cast<void>(count.fetch_add_acq_rel(1));
            auto ended = std::move(seat).arrive_and_end(own_ctx);
            if (count.load_acquire() != (kRounds + 1) * threads) has_failed.store_release(true);
            return ended;
        };
        // The planted participant adds and passes each episode with no wait.
        auto planted = [&count](::fixy::thread::BesideIndex) noexcept {
            for (std::uint32_t round = 1; round <= kRounds + 1; ++round)
                static_cast<void>(count.fetch_add_acq_rel(1));
        };
        static_cast<void>(run_rights(ctx, std::move(seats), threads - slot_count, participant, planted, kOnlyJoins));
    });
    CRUCIBLE_TEST_ASSERT(kTest, count.load_acquire() == (kRounds + 1) * threads);
    return has_failed.load_acquire();
}

// One participant passes each episode alone.
template <Form Kind>
void walk_barrier_alone() noexcept {
    WorkerCtx const ctx{eff::testing::bg()};
    with_barrier<Kind, ShortSpin>(sizes_of(1U), [&ctx](auto& /*barrier*/, auto seats) noexcept {
        auto seat = seats.take_last().expect("the one slot has a seat");
        for (std::uint32_t round = 0; round < 5; ++round)
            seat.arrive_and_wait(ctx);
        CRUCIBLE_TEST_ASSERT(kTest, seat.episodes() == 5);
        static_cast<void>(std::move(seat).arrive_and_end(ctx));
        std::move(seats).expect_empty("the barrier has one slot");
    });
}

// The exit code of the child of a mixed episode, when its two calls returned.
constexpr std::uint8_t kBothReturned = 9;

// One participant ends its seat in the episode in which the other one arrives and
// waits.  Each of the two calls is an arrival of that episode and waits for it, so
// both return.  The other seat then has no episode to end in, so a child process
// runs the two and ends when both calls returned.
template <Form Kind, class Policy>
void end_a_seat_beside_a_wait(std::uint32_t ending_slot) noexcept {
    auto run_two = [ending_slot]() noexcept {
        WorkerCtx const ctx{eff::testing::bg()};
        Atomic<bool> has_ended{false};
        with_barrier<Kind, Policy>(
            sizes_of(2U), [&ctx, &has_ended, ending_slot](auto& /*barrier*/, auto seats) noexcept {
                auto participant = [&has_ended, ending_slot](::fixy::thread::BesideIndex index, auto seat,
                                                             auto const& own_ctx) noexcept {
                    seat.arrive_and_wait(own_ctx);
                    if (index.raw() == ending_slot) {
                        auto ended = std::move(seat).arrive_and_end(own_ctx);
                        has_ended.store_release(true);
                        // The thread runs until the process ends.  ThreadSanitizer
                        // reports a thread that ended with no join.
                        while (has_ended.load_acquire())
                            CRUCIBLE_SPIN_PAUSE;
                        return ended;
                    }
                    seat.arrive_and_wait(own_ctx);
                    while (!has_ended.load_acquire())
                        CRUCIBLE_SPIN_PAUSE;
                    ::fixy::process::exit_now(kTest, kBothReturned);
                };
                static_cast<void>(run_rights(
                    ctx, std::move(seats), 0, participant, [](::fixy::thread::BesideIndex) noexcept {}, kOnlyJoins));
            });
    };
    ::fixy::process::Child child = ::fixy::process::spawn_child(kTest, run_two).expect("the test starts a child");
    ::fixy::process::ChildReport const report =
        ::fixy::process::wait(std::move(child)).expect("the test collects the child");
    CRUCIBLE_TEST_ASSERT(kTest, report.is_exit_with(kBothReturned));
}

// ── Count latch ──────────────────────────────────────────────────────────

// Each writer of a latch run waits a word of the Philox stream of the seed, and
// then extra pauses, before it adds its mark.
void pause_writer(std::uint64_t seed, std::uint32_t writer, std::uint32_t extra) noexcept {
    std::uint32_t const pauses = delay_word(seed, writer) % 2048 + extra;
    for (std::uint32_t pause = 0; pause < pauses; ++pause)
        CRUCIBLE_SPIN_PAUSE;
}

// Each slot adds its mark to a sum and arrives, on a thread of its own, and the
// caller reads the full sum after the latch opens.  Gives true when the caller
// read a sum short of the full one.  The planted writer is the slow one, which
// holds no arrival, so a latch that counts one arrival short opens before it
// adds its mark.
template <class Policy>
[[nodiscard]] bool run_latch(Sizes const& shape, Plant plant, std::uint64_t seed) noexcept {
    Sizes const slots = shape_for(shape, plant);
    std::uint32_t const writers = shape.total;
    std::uint32_t const slot_count = slots.total;
    Atomic<std::uint32_t> sum{0};
    WorkerCtx const ctx{eff::testing::bg()};
    return c::mint_count_latch<Policy, kMaxThreads>(
        ctx, slots.view(), [&sum, &ctx, writers, slot_count, seed](auto& latch, auto arrivals) noexcept -> bool {
            CRUCIBLE_TEST_ASSERT(kTest, !latch.is_open() && latch.arrivals() == slot_count);
            CRUCIBLE_TEST_ASSERT(kTest, arrivals.size() == slot_count);
            auto writer = [&sum, seed](::fixy::thread::BesideIndex index, auto arrival, auto const& own_ctx) noexcept {
                CRUCIBLE_TEST_ASSERT(kTest, arrival.slot().raw() == index.raw());
                pause_writer(seed, index.raw(), 0);
                static_cast<void>(sum.fetch_add_acq_rel(index.raw() + 1));
                return std::move(arrival).arrive(own_ctx);
            };
            auto planted_writer = [&sum, slot_count, seed](::fixy::thread::BesideIndex) noexcept {
                pause_writer(seed, slot_count, kSlowWriterPauses);
                static_cast<void>(sum.fetch_add_acq_rel(slot_count + 1));
            };
            auto read_sum = [&latch, &sum, &ctx]() noexcept {
                latch.wait(ctx);
                return sum.load_acquire();
            };
            std::uint32_t const seen =
                run_rights(ctx, std::move(arrivals), writers - slot_count, writer, planted_writer, read_sum);
            CRUCIBLE_TEST_ASSERT(kTest, latch.is_open());
            return seen != writers * (writers + 1) / 2;
        });
}

// One thread holds each arrival of a latch and arrives for each slot.  The latch
// opens at the last one and not before it, and a wait then returns at once.  The
// scope of the latch gives the value of the body.
template <class Policy>
void walk_latch_alone(Sizes const& shape) noexcept {
    WorkerCtx const ctx{eff::testing::bg()};
    std::uint32_t const total = shape.total;
    std::uint32_t const arrived =
        c::mint_count_latch<Policy, kMaxThreads>(ctx, shape.view(), [&ctx](auto& latch, auto arrivals) noexcept {
            std::uint32_t count = 0;
            for (std::uint32_t slot = latch.arrivals(); slot != 0; --slot) {
                auto arrival = arrivals.take_last().expect("each slot has one arrival");
                CRUCIBLE_TEST_ASSERT(kTest, !latch.is_open() && arrival.slot().raw() == slot - 1);
                static_cast<void>(std::move(arrival).arrive(ctx));
                ++count;
            }
            std::move(arrivals).expect_empty("the loop took each arrival");
            CRUCIBLE_TEST_ASSERT(kTest, latch.is_open());
            latch.wait(ctx);
            return count;
        });
    CRUCIBLE_TEST_ASSERT(kTest, arrived == total);
}

// ── A right in a closure ─────────────────────────────────────────────────

// A thread owns one arrival of a latch, and the calling thread owns the other one.
void arrive_from_two_closures() noexcept {
    WorkerCtx const ctx{eff::testing::bg()};
    static_cast<void>(
        c::mint_count_latch<ShortSpin, 2>(ctx, sizes_of(2U).view(), [&ctx](auto& latch, auto arrivals) noexcept {
            auto beside =
                [arrival = arrivals.take_last().expect("slot 1 has an arrival")](auto const& own_ctx) mutable noexcept {
                    static_cast<void>(std::move(arrival).arrive(own_ctx));
                };
            auto calling = [&ctx, arrival = arrivals.take_last().expect("slot 0 has an arrival")]() mutable noexcept {
                static_cast<void>(std::move(arrival).arrive(ctx));
            };
            run_two_sides(ctx, std::move(beside), std::move(calling));
            CRUCIBLE_TEST_ASSERT(kTest, latch.is_open());
            std::move(arrivals).expect_empty("the latch has two slots");
        }));
}

// A thread owns one seat of a barrier, and the calling thread owns the other one.
// Each adds one to the count before the last episode and reads two after it.
template <Form Kind>
void end_two_seats_from_two_closures() noexcept {
    WorkerCtx const ctx{eff::testing::bg()};
    Atomic<std::uint32_t> count{0};
    with_barrier<Kind, ShortSpin>(sizes_of(2U), [&ctx, &count](auto& /*barrier*/, auto seats) noexcept {
        auto beside = [&count,
                       seat = seats.take_last().expect("slot 1 has a seat")](auto const& own_ctx) mutable noexcept {
            seat.arrive_and_wait(own_ctx);
            static_cast<void>(count.fetch_add_acq_rel(1));
            static_cast<void>(std::move(seat).arrive_and_end(own_ctx));
            CRUCIBLE_TEST_ASSERT(kTest, count.load_acquire() == 2);
        };
        auto calling = [&ctx, &count, seat = seats.take_last().expect("slot 0 has a seat")]() mutable noexcept {
            seat.arrive_and_wait(ctx);
            static_cast<void>(count.fetch_add_acq_rel(1));
            static_cast<void>(std::move(seat).arrive_and_end(ctx));
            CRUCIBLE_TEST_ASSERT(kTest, count.load_acquire() == 2);
        };
        run_two_sides(ctx, std::move(beside), std::move(calling));
        std::move(seats).expect_empty("the barrier has two slots");
    });
}

// ── A body with no linear value ──────────────────────────────────────────

// Arrives for the one slot of a latch.
template <class Arrivals>
void arrive_alone(WorkerCtx const& ctx, Arrivals arrivals) noexcept {
    static_cast<void>(arrivals.take_last().expect("the latch has one slot").arrive(ctx));
    std::move(arrivals).expect_empty("the latch has one slot");
}

// A value that counts its moves.
class MoveCount final {
    std::uint32_t moves_ = 0;

public:
    MoveCount() noexcept = default;
    MoveCount(MoveCount&& from) noexcept : moves_{from.moves_ + 1} {}
    MoveCount(MoveCount const&) = delete("a copy would hide a move");
    MoveCount& operator=(MoveCount const&) = delete("a value counts from its start");
    MoveCount& operator=(MoveCount&&) = delete("a value counts from its start");
    ~MoveCount() = default;
    [[nodiscard]] std::uint32_t moves() const noexcept { return moves_; }
};

// The body stays with the caller, also when the caller gives it up (the body of a scope of
// fixy/concurrent/SlotScope.h).  So no move takes its values out of it.
void run_a_body_that_counts_its_moves() noexcept {
    WorkerCtx const ctx{eff::testing::bg()};
    auto body = [&ctx, count = MoveCount{}](auto& /*latch*/, auto arrivals) noexcept {
        arrive_alone(ctx, std::move(arrivals));
        return count.moves();
    };
    std::uint32_t const moves = c::mint_count_latch<ShortSpin, 1>(ctx, sizes_of(1U).view(), std::move(body));
    CRUCIBLE_TEST_ASSERT(kTest, moves == 0);
}

// So a body can also hold a value that cannot move.
void run_a_body_that_cannot_move() noexcept {
    WorkerCtx const ctx{eff::testing::bg()};
    std::uint32_t const calls = c::mint_count_latch<ShortSpin, 1>(
        ctx, sizes_of(1U).view(),
        [&ctx, count = Atomic<std::uint32_t>{0}](auto& /*latch*/, auto arrivals) mutable noexcept {
            arrive_alone(ctx, std::move(arrivals));
            return count.fetch_add_acq_rel(1) + 1;
        });
    CRUCIBLE_TEST_ASSERT(kTest, calls == 1);
}

// The latch run of a plant, with the next seed until one sees the defect.
// Gives the seed that saw it, or zero.
template <class Policy>
[[nodiscard]] std::uint64_t seed_that_sees_the_short_latch(Sizes const& shape) noexcept {
    for (std::uint64_t seed = 1; seed <= kPlantSeedsMost; ++seed) {
        if (run_latch<Policy>(shape, Plant::one_short, seed)) return seed;
    }
    return 0;
}

}  // namespace

int main() {
    Sizes const spin_group = sizes_of(4U);
    Sizes const small_uneven = sizes_of(1U, 1U, 2U);
    Sizes const one_group = sizes_of(8U);
    Sizes const uneven = sizes_of(5U, 1U, 7U, 3U);
    Sizes const many_groups = sizes_of(2U, 2U, 2U, 2U, 2U, 2U, 2U, 2U, 2U, 2U, 2U, 2U);

    // The children of these runs start before each other thread of the test.
    for (std::uint32_t const ending_slot : ::fixy::FixedArray<std::uint32_t, 2>{0U, 1U}) {
        end_a_seat_beside_a_wait<Form::tree, ShortSpin>(ending_slot);
        end_a_seat_beside_a_wait<Form::tree, ParkAtOnce>(ending_slot);
        end_a_seat_beside_a_wait<Form::central, ShortSpin>(ending_slot);
        end_a_seat_beside_a_wait<Form::central, ParkAtOnce>(ending_slot);
    }

    walk_barrier_alone<Form::tree>();
    walk_barrier_alone<Form::central>();
    // A run that spins first takes at most 4 participants (spins and parks of
    // slot_rig.h), and the larger shapes park at once.
    CRUCIBLE_TEST_ASSERT(kTest, !run_barrier<Form::tree, ShortSpin>(spin_group, Plant::none));
    CRUCIBLE_TEST_ASSERT(kTest, !run_barrier<Form::tree, ShortSpin>(small_uneven, Plant::none));
    CRUCIBLE_TEST_ASSERT(kTest, !run_barrier<Form::tree, ParkAtOnce>(one_group, Plant::none));
    CRUCIBLE_TEST_ASSERT(kTest, !run_barrier<Form::tree, ParkAtOnce>(uneven, Plant::none));
    CRUCIBLE_TEST_ASSERT(kTest, !run_barrier<Form::tree, ParkAtOnce>(many_groups, Plant::none));
    // The central barrier spins with at most 4 participants, as the words of
    // the tree do, and parks with more (spinners on one word).
    CRUCIBLE_TEST_ASSERT(kTest, !run_barrier<Form::central, ShortSpin>(spin_group, Plant::none));
    CRUCIBLE_TEST_ASSERT(kTest, !run_barrier<Form::central, ParkAtOnce>(one_group, Plant::none));
    CRUCIBLE_TEST_ASSERT(kTest, !run_barrier<Form::central, ParkAtOnce>(uneven, Plant::none));
    CRUCIBLE_TEST_ASSERT(kTest, !run_barrier<Form::central, ParkAtOnce>(many_groups, Plant::none));

    walk_latch_alone<ShortSpin>(small_uneven);
    walk_latch_alone<ParkAtOnce>(many_groups);
    for (std::uint64_t seed = 1; seed <= 4; ++seed) {
        CRUCIBLE_TEST_ASSERT(kTest, !run_latch<ShortSpin>(small_uneven, Plant::none, seed));
        CRUCIBLE_TEST_ASSERT(kTest, !run_latch<ParkAtOnce>(uneven, Plant::none, seed));
        CRUCIBLE_TEST_ASSERT(kTest, !run_latch<ParkAtOnce>(many_groups, Plant::none, seed));
    }

    arrive_from_two_closures();
    end_two_seats_from_two_closures<Form::tree>();
    end_two_seats_from_two_closures<Form::central>();
    run_a_body_that_counts_its_moves();
    run_a_body_that_cannot_move();
    ::fixy::check::pass(kTest, "  the barrier and the latch pass each stress run\n");

    // The planted defects (planted defects): each stress test sees its plant.
    CRUCIBLE_TEST_ASSERT(kTest, run_barrier<Form::tree, ShortSpin>(small_uneven, Plant::one_short));
    CRUCIBLE_TEST_ASSERT(kTest, run_barrier<Form::tree, ParkAtOnce>(many_groups, Plant::one_short));
    CRUCIBLE_TEST_ASSERT(kTest, run_barrier<Form::central, ParkAtOnce>(uneven, Plant::one_short));
    std::uint64_t const latch_seed = seed_that_sees_the_short_latch<ShortSpin>(small_uneven);
    CRUCIBLE_TEST_ASSERT(kTest, latch_seed != 0);
    ::fixy::check::pass(kTest, "  each stress run sees its planted defect, the short latch by seed {}\n", latch_seed);
    return 0;
}
