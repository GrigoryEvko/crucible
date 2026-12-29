// Tests of the phaser of fixy/concurrent/Phaser.h.
//
// Each run of many threads counts the writes of each party before a phase and
// reads the count after it: a phaser that lets one party pass early reads a
// count other than the full one.  The shapes hold shards of uneven sizes and
// many shards.  The phaser runs with a short spin and with no spin (SpinFor of
// fixy/concurrent/EventCount.h), so the parks and the wakes run too.  The tsan
// preset runs the same binary.  The runs and the shapes are those of slot_rig.h.
//
// Planted defect
//   The stress test also runs against a planted defect, and it must see it: a
//   phaser that lets one party through early.  The plant gives the phaser one
//   party less than the threads of the run, and the extra thread writes as a
//   party does but never waits.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/concurrent/EventCount.h>
#include <fixy/concurrent/Phaser.h>
#include <fixy/os/ThreadTasks.h>

#include <foundation/core/Atomic.h>
#include <foundation/effects/Ctx.h>

#include <cstdint>
#include <utility>

#include "slot_rig.h"

namespace {

using namespace ::slot_rig;

namespace c = ::fixy::concurrent;
using ::foundation::core::Atomic;

constexpr ::fixy::TestRunnerCtx kTest{eff::testing::test()};

// The slot whose party leaves the phaser first.  Each other party leaves one phase
// after its neighbor.  The shards then become empty from that end on.
enum class LeavesFirst : std::uint8_t {
    first_slot,
    last_slot,
};

// The parties of a phaser with no join and no leave pass each phase as the
// participants of a barrier do.  Then each party leaves at a phase of its
// own, and the others go on.  Gives true when a read saw a count other than the
// full one.
template <class Policy>
[[nodiscard]] bool run_phaser(Sizes const& shape, Plant plant, LeavesFirst order) noexcept {
    Sizes const slots = shape_for(shape, plant);
    std::uint32_t const threads = shape.total;
    std::uint32_t const slot_count = slots.total;
    Atomic<std::uint32_t> count{0};
    Atomic<bool> has_failed{false};
    WorkerCtx const ctx{eff::testing::bg()};
    static_cast<void>(c::mint_phaser<Policy, kMaxThreads>(
        slots.view(), [&count, &has_failed, &ctx, threads, slot_count, order](auto& phaser, auto seats) noexcept {
            CRUCIBLE_TEST_ASSERT(kTest, !phaser.has_ended() && seats.size() == slot_count);
            // After its wait, a party reads its own phase in the phaser, because no
            // phase ends before the party arrives in it.
            auto party = [&phaser, &count, &has_failed, threads, slot_count,
                          order](::fixy::thread::BesideIndex index, auto seat, auto const& own_ctx) noexcept {
                for (std::uint32_t round = 1; round <= kRounds; ++round) {
                    static_cast<void>(count.fetch_add_acq_rel(1));
                    seat.arrive_and_wait(own_ctx);
                    if (count.load_acquire() != round * threads) has_failed.store_release(true);
                    seat.arrive_and_wait(own_ctx);
                    CRUCIBLE_TEST_ASSERT(kTest, phaser.phase() == seat.phase());
                }
                std::uint32_t const extra_phases =
                    order == LeavesFirst::first_slot ? index.raw() : slot_count - 1 - index.raw();
                for (std::uint32_t extra = 0; extra < extra_phases; ++extra)
                    seat.arrive_and_wait(own_ctx);
                if (seat.phase() != 2 * kRounds + extra_phases) has_failed.store_release(true);
                return std::move(seat).arrive_and_leave(own_ctx);
            };
            // The planted party adds and passes each phase with no wait.
            auto planted = [&count](::fixy::thread::BesideIndex) noexcept {
                for (std::uint32_t round = 1; round <= kRounds; ++round)
                    static_cast<void>(count.fetch_add_acq_rel(1));
            };
            static_cast<void>(run_rights(ctx, std::move(seats), threads - slot_count, party, planted, kOnlyJoins));
            CRUCIBLE_TEST_ASSERT(kTest, phaser.has_ended());
            CRUCIBLE_TEST_ASSERT(kTest, phaser.phase() == 2 * kRounds + slot_count - 1);
        }));
    return has_failed.load_acquire();
}

// A party splits a child in its phase, and the child arrives in that phase.
// One thread holds both, so the child leaves and the parent then passes the
// phase alone.
void walk_phaser_split() noexcept {
    WorkerCtx const ctx{eff::testing::bg()};
    static_cast<void>(c::mint_phaser<ShortSpin, 4>(sizes_of(1U).view(), [&ctx](auto& phaser, auto seats) noexcept {
        auto seat = seats.take_last().expect("the one first slot has a seat");
        seat.arrive_and_wait(ctx);
        CRUCIBLE_TEST_ASSERT(kTest, phaser.phase() == 1);
        auto child = seat.split();
        CRUCIBLE_TEST_ASSERT(kTest, child.phase() == 1);
        static_cast<void>(std::move(child).arrive_and_leave(ctx));
        CRUCIBLE_TEST_ASSERT(kTest, phaser.phase() == 1);
        seat.arrive_and_wait(ctx);
        CRUCIBLE_TEST_ASSERT(kTest, phaser.phase() == 2);
        static_cast<void>(std::move(seat).arrive_and_leave(ctx));
        CRUCIBLE_TEST_ASSERT(kTest, phaser.has_ended());
        std::move(seats).expect_empty("the phaser has one first party");
    }));
}

// Each first party splits one child in each phase, and the child leaves in
// that phase, so the count of the parties changes during each phase.
template <class Policy>
void run_phaser_children(Sizes const& shape) noexcept {
    Atomic<bool> has_failed{false};
    WorkerCtx const ctx{eff::testing::bg()};
    static_cast<void>(
        c::mint_phaser<Policy, kMaxThreads>(shape.view(), [&has_failed, &ctx](auto& phaser, auto seats) noexcept {
            auto party = [&has_failed](::fixy::thread::BesideIndex, auto seat, auto const& own_ctx) noexcept {
                for (std::uint32_t round = 0; round < kRounds; ++round) {
                    auto child = seat.split();
                    static_cast<void>(std::move(child).arrive_and_leave(own_ctx));
                    seat.arrive_and_wait(own_ctx);
                }
                if (seat.phase() != kRounds) has_failed.store_release(true);
                return std::move(seat).arrive_and_leave(own_ctx);
            };
            static_cast<void>(
                run_rights(ctx, std::move(seats), 0, party, [](::fixy::thread::BesideIndex) noexcept {}, kOnlyJoins));
            CRUCIBLE_TEST_ASSERT(kTest, phaser.has_ended());
            CRUCIBLE_TEST_ASSERT(kTest, phaser.phase() == kRounds);
        }));
    CRUCIBLE_TEST_ASSERT(kTest, !has_failed.load_acquire());
}

// The one first party splits a child and a child of that child, and each of the two
// passes one phase on the thread that owns it.
void send_two_generations_to_a_thread() noexcept {
    WorkerCtx const ctx{eff::testing::bg()};
    static_cast<void>(c::mint_phaser<ShortSpin, 1>(sizes_of(1U).view(), [&ctx](auto& phaser, auto seats) noexcept {
        auto first = seats.take_last().expect("the one first slot has a seat");
        auto beside = [seat = first.split()](auto const& own_ctx) mutable noexcept {
            auto grandchild = seat.split();
            static_cast<void>(std::move(grandchild).arrive_and_leave(own_ctx));
            seat.arrive_and_wait(own_ctx);
            static_cast<void>(std::move(seat).arrive_and_leave(own_ctx));
        };
        auto calling = [&ctx, seat = std::move(first)]() mutable noexcept {
            seat.arrive_and_wait(ctx);
            static_cast<void>(std::move(seat).arrive_and_leave(ctx));
        };
        run_two_sides(ctx, std::move(beside), std::move(calling));
        CRUCIBLE_TEST_ASSERT(kTest, phaser.has_ended() && phaser.phase() == 1);
        std::move(seats).expect_empty("the phaser has one first party");
    }));
}

}  // namespace

int main() {
    Sizes const small_uneven = sizes_of(1U, 1U, 2U);
    Sizes const uneven = sizes_of(5U, 1U, 7U, 3U);
    Sizes const many_groups = sizes_of(2U, 2U, 2U, 2U, 2U, 2U, 2U, 2U, 2U, 2U, 2U, 2U);

    send_two_generations_to_a_thread();
    walk_phaser_split();
    for (LeavesFirst const order :
         ::fixy::FixedArray<LeavesFirst, 2>{LeavesFirst::first_slot, LeavesFirst::last_slot}) {
        CRUCIBLE_TEST_ASSERT(kTest, !run_phaser<ShortSpin>(small_uneven, Plant::none, order));
        CRUCIBLE_TEST_ASSERT(kTest, !run_phaser<ParkAtOnce>(uneven, Plant::none, order));
        CRUCIBLE_TEST_ASSERT(kTest, !run_phaser<ParkAtOnce>(many_groups, Plant::none, order));
    }
    run_phaser_children<ShortSpin>(small_uneven);
    run_phaser_children<ParkAtOnce>(uneven);
    ::fixy::check::pass(kTest, "  the phaser passes each stress run\n");

    CRUCIBLE_TEST_ASSERT(kTest, run_phaser<ShortSpin>(small_uneven, Plant::one_short, LeavesFirst::first_slot));
    ::fixy::check::pass(kTest, "  the stress run sees its planted defect\n");
    return 0;
}
