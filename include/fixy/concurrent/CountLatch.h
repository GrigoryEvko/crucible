#pragma once

// A count latch for a join: a fixed count of arrivals opens it one time, and
// a waiter waits until it is open, as the latch of a join of N tasks needs.
//
//   auto work = [&](BesideIndex index, auto arrival, auto const& own_ctx) noexcept {
//       ...
//       return std::move(arrival).arrive(own_ctx);
//   };
//   auto value = mint_count_latch<Policy, MaxArrivals>(ctx, group_sizes, [&](auto& latch, auto arrivals) noexcept {
//       auto join = [&]() noexcept { latch.wait(ctx); return ...; };
//       return run_beside_rights(ctx, options, std::move(arrivals), work, join).match(...);
//   });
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
// Scope of a latch
//   mint_count_latch gives its body the latch and one arrival for each slot (the
//   scope of fixy/concurrent/SlotScope.h).  An arrival is the right of one slot
//   to arrive.  The mint then waits until the latch is open.  So the latch lives
//   until each slot arrived.  The proof of an arrival at a latch of a different
//   call site has a different type (foundation/EndProof.h).
//
// End of an arrival
//   arrive is the one consumer of an arrival, and it gives the EndProof of the
//   arrival (the end of a right of fixy/concurrent/SlotScope.h).  When an arrival
//   ends with no arrive, the mint waits for ever.
//
// Waits
//   wait spins or parks by the Policy of the latch (fixy/concurrent/
//   EventCount.h).  Any count of threads can wait.  The word of the groups is
//   also the futex word of the waiters: its top bit says that a waiter sleeps.  A
//   waiter sets that bit while the count is not zero, and it then sleeps while
//   the word holds what it read.  The last arrival finds the bit in the word that
//   its step gives back, and only then it makes the system call of the wake.
//
// Last touch
//   The step of the last arrival opens the latch, and the mint can then return and
//   end the latch before that arrival goes on.  The doors of fixy/os/ThreadTasks.h
//   join their threads inside the body, but a thread of a foreign library can still
//   run.  So the step is the last touch of the latch by an arrival: the wake uses
//   the address of the word and reads no byte there (the wake at an address of
//   fixy/os/Futex.h).  A different object can hold a futex word at that address by
//   then.  Its waiters wake with no cause, and each wait of the base reads its word
//   again after a wake.

#include <fixy/concurrent/Barrier.h>
#include <fixy/concurrent/EventCount.h>
#include <fixy/concurrent/SlotScope.h>
#include <fixy/os/Futex.h>
#include <fixy/os/SpinBudget.h>

#include <foundation/Brand.h>
#include <foundation/ByteSeal.h>
#include <foundation/ChannelBinding.h>
#include <foundation/EndProof.h>
#include <foundation/Linear.h>
#include <foundation/Pinned.h>
#include <foundation/Platform.h>
#include <foundation/Transfer.h>
#include <foundation/algebra/Graded.h>
#include <foundation/alloc/Outbox.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/DoorGates.h>
#include <foundation/core/List.h>
#include <foundation/core/Region.h>
#include <foundation/core/ScopeMint.h>
#include <foundation/effects/Ctx.h>
#include <foundation/os/SpinHint.h>
#include <foundation/os/WaitBudget.h>
#include <foundation/os/WaitEngine.h>

#include <cstddef>
#include <cstdint>

namespace fixy::concurrent {

namespace detail::count_latch {

// The count of one group, or the word of the groups, on a line of its own.
struct alignas(64) CountLine {
    ::fixy::futex::FutexWord remaining{0};
    const unsigned char pad_after_remaining[60]{};
};

// The bit of the word of the groups that a waiter sets before it sleeps (the
// waits).  The count of the groups is at most max_slots of
// fixy/concurrent/SlotScope.h, so it never reaches the bit.
inline constexpr std::uint32_t parked_bit = std::uint32_t{1} << 31;

}  // namespace detail::count_latch

// The right of one slot to arrive at a latch of the class Latch (the scope of a
// latch).  Only the latch makes the binding key of the constructor, so an arrival is
// a proof of its latch (foundation/Transfer.h).  The class names its latch as its
// argument, and the latch names the brand of the scope.  So a closure can hold an
// arrival, as it can hold a seat of a barrier.
template <class Latch>
class [[nodiscard]][[= ::foundation::linear::linear{}]][[= ::foundation::linear::owes_consume{}]]
                   [[= ::foundation::linear::authority{}]][[= ::foundation::transfer::not_shareable{}]]
    LatchArrival final {
    ::foundation::ChannelBinding<Latch> latch_;
    BarrierSlot slot_{std::uint32_t{0}};

public:
    [[nodiscard]] constexpr LatchArrival(Latch& latch, ::foundation::BindingKey<Latch> key, BarrierSlot slot) noexcept
        : latch_{latch, key}, slot_{slot} {}
    LatchArrival(LatchArrival const&) = delete("an arrival is the one right of its slot to arrive");
    LatchArrival& operator=(LatchArrival const&) = delete("an arrival is the one right of its slot to arrive");
    [[nodiscard]] constexpr LatchArrival(LatchArrival&&) noexcept = default;
    LatchArrival& operator=(LatchArrival&&) = delete("an arrival binds one latch for its life");
    ~LatchArrival() = default;

    [[nodiscard]] constexpr BarrierSlot slot() const noexcept { return slot_; }

    // Arrives at the latch, and opens it when it is the last arrival (the
    // shards).  The arrival ends here, and the proof says so.  Complexity: that of
    // take_arrival of the latch.
    template <class Ctx>
        requires CtxFitsBarrier<Ctx, typename Latch::policy_type>
    auto arrive(Ctx const& ctx) && noexcept -> ::foundation::EndProof<LatchArrival> {
        latch_->take_arrival(::foundation::algebra::grade_key<LatchArrival>{}, ctx, slot_);
        latch_.unbind();
        return {};
    }
};

template <class Policy, std::size_t MaxArrivals, ::foundation::brand::IsBrand Brand>
    requires WaitPolicy<Policy> && detail::slot_scope::SlotCount<MaxArrivals>
class[[= ::foundation::transfer::synchronized{}]] CountLatch
    : public ::foundation::Pinned<CountLatch<Policy, MaxArrivals, Brand>> {
public:
    using policy_type = Policy;
    using brand_type = Brand;
    static constexpr std::size_t max_arrivals = MaxArrivals;

    // The right of one slot, and the arrivals of the slots of a latch in the order
    // of the slots.
    using Arrival = LatchArrival<CountLatch>;
    using Rights = ::foundation::core::FixedList<Arrival, MaxArrivals>;

    // The count of the arrivals and of the groups of the shape.
    [[nodiscard]] constexpr std::uint32_t arrivals() const noexcept { return shape_.slots(); }
    [[nodiscard]] constexpr std::uint32_t groups() const noexcept { return shape_.groups(); }

    // True when each slot arrived, with acquire order (the order).
    [[nodiscard]] bool is_open() const noexcept { return is_zero_(open_.remaining.load_acquire()); }

    // Waits until each slot arrived (the waits).
    template <class Ctx>
        requires CtxFitsWaitPolicy<Ctx, Policy>
    void wait(Ctx const& ctx) noexcept {
        if (is_open()) return;
        if constexpr (Policy::should_park) {
            park_until_open_(ctx);
        } else {
            static_cast<void>(ctx);
            ::foundation::os::SpinArm const arm = ::foundation::os::spin_choice_of_process().plain;
            while (!is_open()) {
                ::foundation::os::spin_turn(arm);
            }
        }
    }

    // A latch of groups of the sizes that group_sizes gives (the shards).  Only
    // the scope of the latch calls it.  Each size is above zero, and the sizes
    // sum to at most MaxArrivals.  Complexity: linear in the arrivals.
    CountLatch(detail::slot_scope::ScopeKey const& /*key*/,
               ::foundation::core::View<std::uint32_t const> group_sizes) noexcept
        : shape_{group_sizes} {
        for (std::uint32_t group = 0; group < shape_.groups(); ++group) {
            groups_[group].remaining.store_release(shape_.size_of(group));
        }
        open_.remaining.store_release(shape_.groups());
    }

    // The arrival of each slot.  The scope calls it one time for a latch.
    // Complexity: linear in the arrivals.
    [[nodiscard]] Rights rights_of_each_slot(detail::slot_scope::ScopeKey const& /*key*/) noexcept {
        Rights arrivals{};
        for (std::uint32_t slot = 0; slot < shape_.slots(); ++slot) {
            static_cast<void>(arrivals.append(Arrival{*this, ::foundation::BindingKey<CountLatch>{}, BarrierSlot{slot}})
                                  .expect("a latch has at most MaxArrivals slots"));
        }
        return arrivals;
    }

    // The step of the count of the group of the slot, and of the count of the
    // groups for the last arrival of a group (the shards).  Only an arrival calls
    // it.  A step past zero cannot occur: each slot has one arrival, and each
    // arrival steps one time.  After the step that opens the latch, the arrival
    // reads no member (the last touch), so it takes the address of the word before
    // that step.  Complexity: one step, or two for the last arrival of a group.
    template <class Ctx>
    void take_arrival(::foundation::algebra::grade_key<Arrival> const& /*key*/, Ctx const& ctx,
                      BarrierSlot slot) noexcept {
        std::uint32_t const group = shape_.group_of(slot.raw());
        std::uint32_t const before = groups_[group].remaining.fetch_sub_acq_rel(1);
        CRUCIBLE_FATAL_INVARIANT(before != 0);
        if (before != 1) return;
        ::fixy::futex::WordAddress const address = ::fixy::futex::address_of_word(open_.remaining);
        std::uint32_t const groups_before = open_.remaining.fetch_sub_acq_rel(1);
        CRUCIBLE_FATAL_INVARIANT(!is_zero_(groups_before));
        if constexpr (Policy::should_park) {
            if (groups_before == (detail::count_latch::parked_bit | 1U)) [[unlikely]]
                wake_(ctx, address);
        } else {
            static_cast<void>(ctx);
            static_cast<void>(address);
        }
    }

private:
    // True when the word of the groups counts none, with or without a waiter
    // that sleeps.
    [[nodiscard]] static constexpr bool is_zero_(std::uint32_t word) noexcept {
        return (word & ~detail::count_latch::parked_bit) == 0;
    }

    // Wakes each waiter that sleeps on the word at the address.  It is static, so
    // it reaches no latch (the last touch).
    template <class Ctx>
    CRUCIBLE_COLD static void wake_(Ctx const& ctx, ::fixy::futex::WordAddress address) noexcept {
        static_cast<void>(
            ::fixy::futex::wake_all_at(ctx, address).expect("the kernel refused the futex wake of a count latch"));
    }

    // The wait of a policy that parks: a spin by the wait budget of the process,
    // capped at the budget of the policy, and then a sleep on the word of the
    // groups after each test that finds the latch closed.  Each sleep posts the
    // open envelopes of the thread first (foundation/alloc/Outbox.h).
    template <class Ctx>
    void park_until_open_(Ctx const& ctx) noexcept {
        ::foundation::os::WaitBudget const budget = ::fixy::time::wait_budget_capped_at(
            ::foundation::effects::extract_bare_from_ctx<::foundation::effects::Effect::Nondet>(ctx), Policy::budget);
        auto held = [this]() noexcept { return is_open(); };
        auto park = [this, &ctx]() noexcept {
            ::foundation::alloc::OutboxFlushed const flushed = ::foundation::alloc::flush_thread_outbox(
                ::foundation::effects::extract_bare_from_ctx<::foundation::effects::Effect::Alloc>(ctx));
            static_cast<void>(flushed);
            sleep_one_time_(ctx);
            return ::foundation::os::ParkOutcome::woke;
        };
        ::foundation::os::WaitOutcome const outcome = ::foundation::os::WaitEngine::spin_then_park(budget, held, park);
        CRUCIBLE_FATAL_INVARIANT(outcome == ::foundation::os::WaitOutcome::held);
    }

    // Sets the bit of the waiters in a count that is not zero, and sleeps while
    // the word holds it.  A step of a group between the two changes the word, and
    // then the kernel does not sleep.  The caller tests the count again.
    template <class Ctx>
    void sleep_one_time_(Ctx const& ctx) noexcept {
        std::uint32_t const seen = open_.remaining.load_acquire();
        if (is_zero_(seen)) return;
        std::uint32_t const parked = seen | detail::count_latch::parked_bit;
        if (seen != parked && open_.remaining.cas_acq_rel(seen, parked).is_err()) return;
        static_cast<void>(::fixy::futex::wait(ctx, open_.remaining, parked)
                              .expect("the kernel refused the futex wait of a count latch on its own word"));
    }

    // The count of each group and the word of the groups, which a waiter also
    // writes.  The shape is const.  The byte seal lets no image of bytes start a
    // latch, whose arrivals no mint gave (foundation/ByteSeal.h).
    detail::count_latch::CountLine groups_[MaxArrivals]{};
    detail::count_latch::CountLine open_{};
    detail::slot_scope::Groups<MaxArrivals> const shape_;
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
};

// A context and a body that fit the scope of a latch: the context can wait by
// the policy, and the body fits the scope.
template <class Ctx, class Policy, class Body, class Latch>
concept CtxFitsCountLatch = CtxFitsWaitPolicy<Ctx, Policy> && detail::slot_scope::BodyLeavesScope<Body, Latch>;

// Builds a latch of groups of the sizes that group_sizes gives, calls
// body(latch, arrivals) one time, waits until each slot arrived, and gives the
// value of the body, or Unit (the scope of a latch).  Each size is above zero, and
// the sizes sum to at most MaxArrivals.  The pack Refused takes each explicit
// template argument after the two named ones and refuses it, so no caller names
// the brand of the scope.  Complexity: linear in the arrivals.
template <class Policy, std::size_t MaxArrivals, class... Refused, class Ctx, class Body,
          ::foundation::brand::IsBrand Fresh = CRUCIBLE_SCOPE_BRAND>
    requires ::foundation::core::NamesNoArgument<Refused...>
          && CtxFitsCountLatch<Ctx, Policy, Body, CountLatch<Policy, MaxArrivals, Fresh>>
[[nodiscard]] CRUCIBLE_INLINE detail::slot_scope::scope_value_t<Body, CountLatch<Policy, MaxArrivals, Fresh>>
mint_count_latch(Ctx const& ctx, ::foundation::core::View<std::uint32_t const> group_sizes, Body&& body) noexcept {
    return detail::slot_scope::ScopeDoor::run<CountLatch<Policy, MaxArrivals, Fresh>>(
        group_sizes, static_cast<Body&&>(body),
        [&ctx](auto& latch, detail::slot_scope::ScopeKey const& /*key*/) noexcept { latch.wait(ctx); });
}

// A body that does not fit the scope binds to this overload, so the refusal gives
// the reasons.
template <class Policy, std::size_t MaxArrivals, class... Refused, class Ctx, class Body,
          ::foundation::brand::IsBrand Fresh = CRUCIBLE_SCOPE_BRAND>
    requires ::foundation::core::NamesNoArgument<Refused...> && CtxFitsWaitPolicy<Ctx, Policy>
              && (!detail::slot_scope::BodyLeavesScope<Body, CountLatch<Policy, MaxArrivals, Fresh>>)
void mint_count_latch(Ctx const& ctx, ::foundation::core::View<std::uint32_t const> group_sizes,
                      Body&& body) = delete("mint_count_latch: " CRUCIBLE_SLOT_SCOPE_BODY_REFUSAL);

}  // namespace fixy::concurrent
