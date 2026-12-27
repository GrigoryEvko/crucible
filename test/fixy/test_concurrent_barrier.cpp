// Tests of the tree barrier and the central barrier of
// fixy/concurrent/Barrier.h, the count latch of
// fixy/concurrent/CountLatch.h and the phaser of fixy/concurrent/Phaser.h.
//
// Each run of many threads counts the writes of each participant before an
// episode and reads the count after it: a barrier that lets one participant
// pass early reads a count other than the full one.  The shapes hold one
// group, groups of uneven sizes, and more groups than one level of the tree
// over the groups holds.  Each primitive runs with Spin and with SpinThenPark
// of fixy/concurrent/EventCount.h, so the parks and the wakes run too.  The
// tsan preset runs the same binary.
//
// Spinners on one word
//   ThreadSanitizer guards the atomics of one address with a lock that many
//   spinning readers can hold against the one writer.  A run of the central
//   barrier with 24 spinners on its one release word stopped under tsan, with
//   the last arrival in its store.  So the central barrier spins only in a
//   run of 8 participants, and parks in the runs of more.  The tree spreads
//   its spinners over the words of its groups and of its leaders, and the
//   phaser over its shards.
//
// Spinners and cores
//   A spin-only wait with more spinners than free cores ends only at the
//   edges of a slice of the scheduler, so its count of instructions follows
//   the load of the host.  So each Spin run takes at most 4 participants,
//   and the shapes of 8, 16 and 24 participants run under SpinThenPark,
//   which parks.  Each shape and each plant keeps a run.  The same hazard in
//   product code, a spinner that waits for a thread that lost its core, is
//   the work of the preemption sign and the back-off of the spin-only waits
//   of the wait budget, so the smaller Spin runs hide nothing that the base
//   leaves open.
//
// Planted defects
//   Each stress test also runs against a planted defect, and it must see the
//   defect: a barrier and a phaser that let one participant through early,
//   and a latch that opens one arrival short.  The plant gives the primitive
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
#include <fixy/concurrent/Phaser.h>
#include <fixy/os/ThreadTasks.h>

#include <foundation/Platform.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Philox.h>
#include <foundation/effects/Ctx.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

namespace c = ::fixy::concurrent;
namespace eff = ::foundation::effects;
using ::foundation::core::Atomic;

constexpr ::fixy::TestRunnerCtx kTest{eff::testing::test()};

// The context of the bodies: Block and Nondet admit the park of SpinThenPark
// and the futex of its wake, and Alloc admits the flush of the outbox before
// the park.
using WorkerCtx =
    eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Alloc, eff::Effect::Block, eff::Effect::Nondet>>;
using StarterCtx = eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Alloc>>;

// A budget of no spin, so each wait of the parking runs parks at once.
using ParkAtOnce = c::SpinThenPark<0>;

constexpr std::size_t kMaxThreads = 32;
using Count = ::fixy::thread::BesideCount<kMaxThreads>;
constexpr std::uint32_t kRounds = 400;
constexpr std::uint64_t kPlantSeedsMost = 64;
// The extra pauses of the planted slow writer of a latch run.
constexpr std::uint32_t kSlowWriterPauses = 1U << 16;

// Whether a run plants its defect (planted defects).
enum class Plant : std::uint8_t {
    none,
    one_short,
};

// The sizes of the groups of a shape, with their count and their sum.
struct Sizes {
    ::fixy::FixedArray<std::uint32_t, kMaxThreads> sizes{};
    std::uint32_t count = 0;
    std::uint32_t total = 0;

    [[nodiscard]] ::fixy::View<std::uint32_t const> view() const noexcept {
        return sizes.view().window(0, count).expect("the count of the groups fits the sizes");
    }
};

// The shape of groups of the sizes that the arguments give.
template <class... Size>
    requires(sizeof...(Size) <= kMaxThreads && (std::same_as<Size, std::uint32_t> && ...))
[[nodiscard]] Sizes sizes_of(Size... list) noexcept {
    Sizes out{};
    auto const add = [&out](std::uint32_t size) noexcept {
        out.sizes.set(::fixy::Index<kMaxThreads>::check(out.count).expect("the list fits the sizes"), size);
        ++out.count;
        out.total += size;
    };
    (add(list), ...);
    return out;
}

// The shape for the plant: the last group holds one participant less.  The
// last group of each planted shape holds two or more.
[[nodiscard]] Sizes shape_for(Sizes const& shape, Plant plant) noexcept {
    if (plant == Plant::none) return shape;
    Sizes out = shape;
    ::fixy::Index<kMaxThreads> const last = ::fixy::Index<kMaxThreads>::check(out.count - 1).expect("a group");
    CRUCIBLE_FATAL_INVARIANT(out.sizes.at(last) >= 2);
    out.sizes.set(last, out.sizes.at(last) - 1);
    --out.total;
    return out;
}

// Starts one thread for each index below the count, and each runs the body.
template <class Body>
void run_threads(std::uint32_t count, Body&& body) noexcept {
    ::fixy::thread::run_beside_each(StarterCtx{eff::testing::bg()}, ::fixy::thread::ThreadOptions{},
                                    Count::check(count).expect("the count is at most kMaxThreads"),
                                    static_cast<Body&&>(body), []() noexcept {})
        .expect("the door starts the threads");
}

// A word of the Philox stream of a seed at a position.
[[nodiscard]] std::uint32_t delay_word(std::uint64_t seed, std::uint64_t position) noexcept {
    ::fixy::Philox4x32::Counter const block = ::fixy::Philox4x32::generate(position, seed);
    return block.at(::foundation::core::index<0>());
}

// ── Tree barrier and central barrier ─────────────────────────────────────

// Each participant adds one to the count before the first episode of a
// round, and each reads the full count after it.  The second episode keeps
// the adds of the next round after each read of this one.  The last round has
// one episode, which ends the seat and waits as each other one does.  Gives
// true when a read saw a count other than the full one.  Form is TreeBarrier or
// CentralBarrier.
template <template <class, std::size_t> class Form, class Policy>
[[nodiscard]] bool run_barrier(Sizes const& shape, Plant plant) noexcept {
    using Barrier = Form<Policy, kMaxThreads>;
    Sizes const seats = shape_for(shape, plant);
    auto boxed = ::fixy::mint_box<Barrier>(eff::testing::test().alloc, seats.view());
    Atomic<std::uint32_t> count{0};
    Atomic<bool> has_failed{false};
    std::uint32_t const threads = shape.total;
    std::uint32_t const seat_count = seats.total;
    boxed = ::fixy::with_mut(std::move(boxed), [&count, &has_failed, threads, seat_count](Barrier& barrier) noexcept {
        CRUCIBLE_TEST_ASSERT(kTest, barrier.participants() == seat_count);
        auto body = [&barrier, &count, &has_failed, threads, seat_count](::fixy::thread::BesideIndex index) noexcept {
            if (index.raw() == seat_count) {
                // The planted participant: it adds and passes each episode
                // with no wait.
                for (std::uint32_t round = 1; round <= kRounds + 1; ++round)
                    static_cast<void>(count.fetch_add_acq_rel(1));
                return;
            }
            auto seat = barrier.claim_seat(c::BarrierSlot{index.raw()}).expect("each slot has one seat");
            WorkerCtx const ctx{eff::testing::bg()};
            for (std::uint32_t round = 1; round <= kRounds; ++round) {
                static_cast<void>(count.fetch_add_acq_rel(1));
                seat.arrive_and_wait(ctx);
                if (count.load_acquire() != round * threads) has_failed.store_release(true);
                seat.arrive_and_wait(ctx);
            }
            if (seat.episodes() != 2 * kRounds) has_failed.store_release(true);
            static_cast<void>(count.fetch_add_acq_rel(1));
            std::move(seat).arrive_and_end(ctx);
            if (count.load_acquire() != (kRounds + 1) * threads) has_failed.store_release(true);
        };
        run_threads(threads, std::move(body));
        barrier.claim_seat(c::BarrierSlot{0}).expect_none("slot 0 gave its one seat");
        barrier.claim_seat(c::BarrierSlot{seat_count}).expect_none("a slot past the participants has no seat");
    });
    CRUCIBLE_TEST_ASSERT(kTest, count.load_acquire() == (kRounds + 1) * threads);
    return has_failed.load_acquire();
}

// One participant passes each episode alone.
template <template <class, std::size_t> class Form>
void walk_barrier_alone() noexcept {
    using Barrier = Form<c::Spin, 4>;
    Sizes const shape = sizes_of(1U);
    auto boxed = ::fixy::mint_box<Barrier>(eff::testing::test().alloc, shape.view());
    boxed = ::fixy::with_mut(std::move(boxed), [](Barrier& barrier) noexcept {
        auto seat = barrier.claim_seat(c::BarrierSlot{0}).expect("the one slot has a seat");
        WorkerCtx const ctx{eff::testing::bg()};
        for (std::uint32_t round = 0; round < 5; ++round)
            seat.arrive_and_wait(ctx);
        CRUCIBLE_TEST_ASSERT(kTest, seat.episodes() == 5);
        std::move(seat).arrive_and_end(ctx);
    });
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
            auto join = [&ctx, writers, slot_count, planted_writer, read_sum]() noexcept {
                return ::fixy::thread::run_beside_each(ctx, ::fixy::thread::ThreadOptions{},
                                                       Count::check(writers - slot_count).expect("one plant or none"),
                                                       planted_writer, read_sum)
                    .expect("the door starts the planted writer");
            };
            std::uint32_t const seen = ::fixy::thread::run_beside_rights(ctx, ::fixy::thread::ThreadOptions{},
                                                                         std::move(arrivals), writer, join)
                                           .match([](std::uint32_t value) noexcept { return value; },
                                                  [](auto /*refusal*/) noexcept -> std::uint32_t {
                                                      ::fixy::fatal("the door starts a thread for each arrival");
                                                  });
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

// ── Phaser ───────────────────────────────────────────────────────────────

// The parties of a phaser with no join and no leave pass each phase as the
// participants of a barrier do.  Then each party leaves at a phase of its
// own, and the others go on: party k leaves after k more phases.  Gives true
// when a read saw a count other than the full one.
template <class Policy>
[[nodiscard]] bool run_phaser(Sizes const& shape, Plant plant) noexcept {
    using Phaser = c::Phaser<Policy, kMaxThreads>;
    Sizes const seats = shape_for(shape, plant);
    auto boxed = ::fixy::mint_box<Phaser>(eff::testing::test().alloc, seats.view());
    Atomic<std::uint32_t> count{0};
    Atomic<bool> has_failed{false};
    std::uint32_t const threads = shape.total;
    std::uint32_t const seat_count = seats.total;
    boxed = ::fixy::with_mut(std::move(boxed), [&count, &has_failed, threads, seat_count](Phaser& phaser) noexcept {
        auto body = [&phaser, &count, &has_failed, threads, seat_count](::fixy::thread::BesideIndex index) noexcept {
            if (index.raw() == seat_count) {
                // The planted party: it adds and passes each phase with no
                // wait.
                for (std::uint32_t round = 1; round <= kRounds; ++round)
                    static_cast<void>(count.fetch_add_acq_rel(1));
                return;
            }
            auto seat = phaser.claim_seat(c::BarrierSlot{index.raw()}).expect("each first slot has one seat");
            WorkerCtx const ctx{eff::testing::bg()};
            for (std::uint32_t round = 1; round <= kRounds; ++round) {
                static_cast<void>(count.fetch_add_acq_rel(1));
                seat.arrive_and_wait(ctx);
                if (count.load_acquire() != round * threads) has_failed.store_release(true);
                seat.arrive_and_wait(ctx);
            }
            for (std::uint32_t extra = 0; extra < index.raw(); ++extra)
                seat.arrive_and_wait(ctx);
            if (seat.phase() != 2 * kRounds + index.raw()) has_failed.store_release(true);
            std::move(seat).arrive_and_leave(ctx);
        };
        run_threads(threads, std::move(body));
        CRUCIBLE_TEST_ASSERT(kTest, phaser.has_ended());
        CRUCIBLE_TEST_ASSERT(kTest, phaser.phase() == 2 * kRounds + seat_count - 1);
    });
    return has_failed.load_acquire();
}

// A party splits a child in its phase, and the child arrives in that phase.
// One thread holds both, so the child leaves and the parent then passes the
// phase alone.
void walk_phaser_split() noexcept {
    using Phaser = c::Phaser<c::Spin, 4>;
    Sizes const shape = sizes_of(1U);
    auto boxed = ::fixy::mint_box<Phaser>(eff::testing::test().alloc, shape.view());
    boxed = ::fixy::with_mut(std::move(boxed), [](Phaser& phaser) noexcept {
        auto seat = phaser.claim_seat(c::BarrierSlot{0}).expect("the one first slot has a seat");
        WorkerCtx const ctx{eff::testing::bg()};
        seat.arrive_and_wait(ctx);
        CRUCIBLE_TEST_ASSERT(kTest, phaser.phase() == 1);
        auto child = seat.split();
        CRUCIBLE_TEST_ASSERT(kTest, child.phase() == 1);
        std::move(child).arrive_and_leave(ctx);
        CRUCIBLE_TEST_ASSERT(kTest, phaser.phase() == 1);
        seat.arrive_and_wait(ctx);
        CRUCIBLE_TEST_ASSERT(kTest, phaser.phase() == 2);
        std::move(seat).arrive_and_leave(ctx);
        CRUCIBLE_TEST_ASSERT(kTest, phaser.has_ended());
    });
}

// Each first party splits one child in each phase, and the child leaves in
// that phase, so the count of the parties changes during each phase.
template <class Policy>
void run_phaser_children(Sizes const& shape) noexcept {
    using Phaser = c::Phaser<Policy, kMaxThreads>;
    auto boxed = ::fixy::mint_box<Phaser>(eff::testing::test().alloc, shape.view());
    Atomic<bool> has_failed{false};
    std::uint32_t const parties = shape.total;
    boxed = ::fixy::with_mut(std::move(boxed), [&has_failed, parties](Phaser& phaser) noexcept {
        auto body = [&phaser, &has_failed](::fixy::thread::BesideIndex index) noexcept {
            auto seat = phaser.claim_seat(c::BarrierSlot{index.raw()}).expect("each first slot has one seat");
            WorkerCtx const ctx{eff::testing::bg()};
            for (std::uint32_t round = 0; round < kRounds; ++round) {
                auto child = seat.split();
                std::move(child).arrive_and_leave(ctx);
                seat.arrive_and_wait(ctx);
            }
            if (seat.phase() != kRounds) has_failed.store_release(true);
            std::move(seat).arrive_and_leave(ctx);
        };
        run_threads(parties, std::move(body));
        CRUCIBLE_TEST_ASSERT(kTest, phaser.has_ended());
        CRUCIBLE_TEST_ASSERT(kTest, phaser.phase() == kRounds);
    });
    CRUCIBLE_TEST_ASSERT(kTest, !has_failed.load_acquire());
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

    walk_barrier_alone<c::TreeBarrier>();
    walk_barrier_alone<c::CentralBarrier>();
    // A Spin run takes at most 4 participants (spinners and cores), and the
    // larger shapes run under the policy that parks.
    CRUCIBLE_TEST_ASSERT(kTest, !run_barrier<c::TreeBarrier, c::Spin>(spin_group, Plant::none));
    CRUCIBLE_TEST_ASSERT(kTest, !run_barrier<c::TreeBarrier, c::Spin>(small_uneven, Plant::none));
    CRUCIBLE_TEST_ASSERT(kTest, !run_barrier<c::TreeBarrier, ParkAtOnce>(one_group, Plant::none));
    CRUCIBLE_TEST_ASSERT(kTest, !run_barrier<c::TreeBarrier, ParkAtOnce>(uneven, Plant::none));
    CRUCIBLE_TEST_ASSERT(kTest, !run_barrier<c::TreeBarrier, ParkAtOnce>(many_groups, Plant::none));
    // The central barrier spins with at most 4 participants, as the words of
    // the tree do, and parks with more (spinners on one word).
    CRUCIBLE_TEST_ASSERT(kTest, !run_barrier<c::CentralBarrier, c::Spin>(spin_group, Plant::none));
    CRUCIBLE_TEST_ASSERT(kTest, !run_barrier<c::CentralBarrier, ParkAtOnce>(one_group, Plant::none));
    CRUCIBLE_TEST_ASSERT(kTest, !run_barrier<c::CentralBarrier, ParkAtOnce>(uneven, Plant::none));
    CRUCIBLE_TEST_ASSERT(kTest, !run_barrier<c::CentralBarrier, ParkAtOnce>(many_groups, Plant::none));

    walk_latch_alone<c::Spin>(small_uneven);
    walk_latch_alone<ParkAtOnce>(many_groups);
    for (std::uint64_t seed = 1; seed <= 4; ++seed) {
        CRUCIBLE_TEST_ASSERT(kTest, !run_latch<c::Spin>(small_uneven, Plant::none, seed));
        CRUCIBLE_TEST_ASSERT(kTest, !run_latch<ParkAtOnce>(uneven, Plant::none, seed));
        CRUCIBLE_TEST_ASSERT(kTest, !run_latch<ParkAtOnce>(many_groups, Plant::none, seed));
    }

    walk_phaser_split();
    CRUCIBLE_TEST_ASSERT(kTest, !run_phaser<c::Spin>(small_uneven, Plant::none));
    CRUCIBLE_TEST_ASSERT(kTest, !run_phaser<ParkAtOnce>(uneven, Plant::none));
    CRUCIBLE_TEST_ASSERT(kTest, !run_phaser<ParkAtOnce>(many_groups, Plant::none));
    run_phaser_children<c::Spin>(small_uneven);
    run_phaser_children<ParkAtOnce>(uneven);
    ::fixy::check::pass(kTest, "  the barrier, the latch and the phaser pass each stress run\n");

    // The planted defects (planted defects): each stress test sees its plant.
    CRUCIBLE_TEST_ASSERT(kTest, run_barrier<c::TreeBarrier, c::Spin>(small_uneven, Plant::one_short));
    CRUCIBLE_TEST_ASSERT(kTest, run_barrier<c::TreeBarrier, ParkAtOnce>(many_groups, Plant::one_short));
    CRUCIBLE_TEST_ASSERT(kTest, run_barrier<c::CentralBarrier, ParkAtOnce>(uneven, Plant::one_short));
    CRUCIBLE_TEST_ASSERT(kTest, run_phaser<c::Spin>(small_uneven, Plant::one_short));
    std::uint64_t const latch_seed = seed_that_sees_the_short_latch<c::Spin>(small_uneven);
    CRUCIBLE_TEST_ASSERT(kTest, latch_seed != 0);
    ::fixy::check::pass(kTest, "  each stress run sees its planted defect, the short latch by seed {}\n", latch_seed);
    return 0;
}
