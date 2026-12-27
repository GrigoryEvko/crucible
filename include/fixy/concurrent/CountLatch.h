#pragma once

// A count latch for a join: a fixed count of arrivals opens it one time, and
// a waiter waits until it is open, as the latch of a join of N tasks needs.
//
//   CountLatch<Policy, MaxArrivals> latch{group_sizes};
//   auto arrival = latch.claim_arrival(slot);   // an Option, one for each slot
//   std::move(arrival).arrive(ctx);             // on the thread of the slot
//   latch.wait(ctx);                            // on the thread of the join
//
// The join of two parties, such as the join of a pool, takes the PairLatch of
// the pool and not this latch.
//
// Shards
//   The caller gives the size of each group, as for the tree barrier of
//   fixy/concurrent/Barrier.h, and the arrivals of a group take contiguous
//   slots.  Each group has a count on a line of its own, which only the
//   arrivals of the group step, and the latch has one count of the groups
//   that are not complete.  An arrival steps the count of its group.  The
//   last arrival of a group steps the count of the groups, and the last one
//   of those opens the latch.  So the arrivals of a group share one line, and
//   each group touches the line of the groups one time, in place of one line
//   for all the arrivals.
//
// Order
//   Each step is a read-modify-write with acquire and release order, so the
//   steps of each group and of the groups form one chain.  The writes of
//   each arrival before its step happen before the read of the waiter that
//   finds the latch open.
//
// Arrivals
//   An arrival is the right of one slot to arrive, and the latch gives each
//   slot one arrival for its life (claim_arrival).  The arrive consumes it,
//   so no slot arrives two times.  An arrival binds its latch, so the move of
//   an arrival leaves the source empty (foundation/ChannelBinding.h).  A slot
//   that never arrives keeps the latch closed.
//
// End of an arrival
//   An arrival is linear and owes a consume (foundation/Linear.h), and arrive is
//   its one consumer.  The compiler refuses the drop door and an arrival that
//   ends inside its Option.  The rule must-consume counts a named arrival that a
//   path leaves live, and an arrival with no name that the code discards.  Nothing
//   sees an arrival that ends in a holder whose own && member returns early, in a
//   member function with an explicit object parameter by value, in a
//   foundation::Locked or in a class with scope_end_door.  No type sees a slot
//   that nobody claims.
//
// Life of a latch
//   The last arrival opens the latch and then notifies the waiters.  So a waiter
//   can return before that notify.  The latch must live until each arrive
//   returned, such as until the join of the threads that arrive.
//
// Waits
//   wait is wait_for of fixy/concurrent/EventCount.h with the Policy of the
//   latch, and the last arrival notifies the event count of the latch when a
//   waiter can park.  Any count of threads can wait.

#include <fixy/concurrent/Barrier.h>
#include <fixy/concurrent/EventCount.h>
#include <fixy/os/Futex.h>

#include <foundation/ChannelBinding.h>
#include <foundation/Linear.h>
#include <foundation/Pinned.h>
#include <foundation/Platform.h>
#include <foundation/Transfer.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Region.h>
#include <foundation/effects/Ctx.h>

#include <cstddef>
#include <cstdint>

namespace fixy::concurrent {

namespace detail::count_latch {

// The count of one group, or of the groups, on a line of its own.
struct alignas(64) CountLine {
    ::foundation::core::Atomic<std::uint32_t> remaining{0};
    const unsigned char pad_after_remaining[60]{};
};

// The shape of a latch (the shards): the group of each slot, the size of
// each group, and the counts of the slots and of the groups.  The latch holds
// it as a const member, so no thread writes it after the construction.
template <std::size_t MaxArrivals>
class Shape {
public:
    // The shape of groups of the sizes that sizes gives.  Each size is above
    // zero, and the sizes sum to at most MaxArrivals.  Complexity: linear in
    // the arrivals.
    explicit Shape(::foundation::core::View<std::uint32_t const> sizes) noexcept {
        CRUCIBLE_PRE(sizes.size() > 0 && sizes.size() <= MaxArrivals);
        for (std::uint32_t const size : sizes) {
            CRUCIBLE_PRE(size > 0 && size <= MaxArrivals - arrivals_);
            group_size_[groups_] = size;
            for (std::uint32_t local = 0; local < size; ++local) {
                slot_group_[arrivals_ + local] = groups_;
            }
            arrivals_ += size;
            ++groups_;
        }
    }

    // The group of a slot below the count of the arrivals, and the size of a
    // group below the count of the groups.
    [[nodiscard]] constexpr std::uint32_t group_of(std::uint32_t slot) const noexcept { return slot_group_[slot]; }
    [[nodiscard]] constexpr std::uint32_t size_of(std::uint32_t group) const noexcept { return group_size_[group]; }
    [[nodiscard]] constexpr std::uint32_t arrivals() const noexcept { return arrivals_; }
    [[nodiscard]] constexpr std::uint32_t groups() const noexcept { return groups_; }

private:
    std::uint32_t slot_group_[MaxArrivals]{};
    std::uint32_t group_size_[MaxArrivals]{};
    std::uint32_t arrivals_ = 0;
    std::uint32_t groups_ = 0;
};

}  // namespace detail::count_latch

template <class Policy, std::size_t MaxArrivals>
    requires WaitPolicy<Policy> && (MaxArrivals > 0) && (MaxArrivals <= 4096)
class[[= ::foundation::transfer::synchronized{}]] CountLatch
    : public ::foundation::Pinned<CountLatch<Policy, MaxArrivals>> {
public:
    using policy_type = Policy;
    static constexpr std::size_t max_arrivals = MaxArrivals;

    // The right of one slot to arrive (the arrivals).  Only the latch builds
    // an arrival, so an arrival is a proof of its latch (foundation/Transfer.h).
    class [[nodiscard]][[= ::foundation::linear::linear{}]][[= ::foundation::linear::owes_consume{}]][
        [= ::foundation::linear::authority{}]][[= ::foundation::transfer::not_shareable{}]] Arrival final {
        ::foundation::ChannelBinding<CountLatch> latch_;
        BarrierSlot slot_{std::uint32_t{0}};

        constexpr Arrival(CountLatch& latch, BarrierSlot slot) noexcept
            : latch_{latch, ::foundation::BindingKey<CountLatch>{}}, slot_{slot} {}
        friend class CountLatch;

    public:
        Arrival(Arrival const&) = delete("an arrival is the one right of its slot to arrive");
        Arrival& operator=(Arrival const&) = delete("an arrival is the one right of its slot to arrive");
        [[nodiscard]] constexpr Arrival(Arrival&&) noexcept = default;
        Arrival& operator=(Arrival&&) = delete("an arrival binds one latch for its life");
        ~Arrival() = default;

        [[nodiscard]] constexpr BarrierSlot slot() const noexcept { return slot_; }

        // Arrives at the latch, and opens it when it is the last arrival (the
        // shards).  The arrival ends here.  Complexity: one step of the count
        // of the group, and one of the count of the groups for the last
        // arrival of a group.
        template <class Ctx>
            requires CtxFitsBarrier<Ctx, Policy>
        void arrive(Ctx const& ctx) && noexcept {
            latch_->arrive_(ctx, slot_);
            latch_.unbind();
        }
    };

    // A latch of groups of the sizes that group_sizes gives (the shards).
    // Each size is above zero, and the sizes sum to at most MaxArrivals.
    // Complexity: linear in the arrivals.
    explicit CountLatch(::foundation::core::View<std::uint32_t const> group_sizes) noexcept : shape_{group_sizes} {
        for (std::uint32_t group = 0; group < shape_.groups(); ++group) {
            groups_[group].remaining.store_release(shape_.size_of(group));
        }
        open_.remaining.store_release(shape_.groups());
    }

    // The count of the arrivals and of the groups of the shape.
    [[nodiscard]] constexpr std::uint32_t arrivals() const noexcept { return shape_.arrivals(); }
    [[nodiscard]] constexpr std::uint32_t groups() const noexcept { return shape_.groups(); }

    // The arrival of the slot, or no arrival when the slot is past the count
    // or its arrival was claimed before (the arrivals).  A claim door: one
    // exchange of the claim word of the slot makes the arrival, and only the
    // thread of the arrival steps its group after it.
    [[nodiscard]] ::foundation::core::Option<Arrival> claim_arrival(BarrierSlot slot) noexcept {
        if (slot.raw() >= shape_.arrivals()) return ::foundation::core::none;
        if (claimed_[slot.raw()].exchange_acq_rel(1) != 0) return ::foundation::core::none;
        return ::foundation::core::Option<Arrival>::some(Arrival{*this, slot});
    }

    // True when each slot arrived, with acquire order (the order).
    [[nodiscard]] bool is_open() const noexcept { return open_.remaining.load_acquire() == 0; }

    // Waits until each slot arrived (the waits).
    template <class Ctx>
        requires CtxFitsWaitPolicy<Ctx, Policy>
    void wait(Ctx const& ctx) noexcept {
        wait_for<Policy>(ctx, events_, [this]() noexcept { return is_open(); });
    }

private:
    // The step of the count of the group of the slot, and of the count of the
    // groups for the last arrival of a group (the shards).  A step past zero
    // cannot occur: each slot has one arrival, and each arrival steps one time.
    template <class Ctx>
    void arrive_(Ctx const& ctx, BarrierSlot slot) noexcept {
        std::uint32_t const group = shape_.group_of(slot.raw());
        std::uint32_t const before = groups_[group].remaining.fetch_sub_acq_rel(1);
        CRUCIBLE_FATAL_INVARIANT(before != 0);
        if (before != 1) return;
        std::uint32_t const groups_before = open_.remaining.fetch_sub_acq_rel(1);
        CRUCIBLE_FATAL_INVARIANT(groups_before != 0);
        if (groups_before != 1) return;
        if constexpr (Policy::should_park) {
            events_.notify_all(ctx);
        } else {
            static_cast<void>(ctx);
        }
    }

    // The count of each group, the count of the groups, the claim of each
    // slot and the event count of the waiters.  The shape is const.
    detail::count_latch::CountLine groups_[MaxArrivals]{};
    detail::count_latch::CountLine open_{};
    ::foundation::core::Atomic<std::uint32_t> claimed_[MaxArrivals]{};
    EventCount events_{};
    detail::count_latch::Shape<MaxArrivals> const shape_;
};

}  // namespace fixy::concurrent
