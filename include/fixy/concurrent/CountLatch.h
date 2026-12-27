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
//   mint_count_latch builds the latch in its frame, and it gives the body the
//   latch and the arrivals of all its slots, in one list in the order of the
//   slots.  An arrival is the right of one slot to arrive.  No other door makes
//   one, so no slot stays without an owner, and no code gets a second arrival of
//   a slot.  The mint then waits until the latch is open.  So the latch lives
//   until each slot arrived.
//
//   The latch and its arrivals carry the brand of the call site of the mint
//   (foundation/Brand.h).  The result of the body names no value of that brand,
//   so no arrival leaves the scope.  The proof of an arrival at a latch of a
//   different call site has a different type (foundation/EndProof.h).
//
// End of an arrival
//   An arrival is linear and owes a consume (foundation/Linear.h).  arrive is its
//   one consumer, and it gives the EndProof of the arrival.  run_beside_rights of
//   fixy/os/ThreadTasks.h asks each thread for that proof, so a body that lets
//   its arrival end on some path does not compile.  In other code, the rule
//   must-consume counts an arrival, or the list of the arrivals, that a path
//   leaves live or that the code discards.  Nothing sees an arrival that ends in
//   a holder whose own && member returns early, in a member function with an
//   explicit object parameter by value, in a foundation::Locked or in a class with
//   scope_end_door.  The mint then waits for ever.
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
#include <fixy/os/Futex.h>
#include <fixy/os/SpinBudget.h>

#include <foundation/Brand.h>
#include <foundation/ByteSeal.h>
#include <foundation/ChannelBinding.h>
#include <foundation/EndProof.h>
#include <foundation/Linear.h>
#include <foundation/NoObject.h>
#include <foundation/Pinned.h>
#include <foundation/Platform.h>
#include <foundation/Transfer.h>
#include <foundation/algebra/Graded.h>
#include <foundation/alloc/Outbox.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Choice.h>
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
#include <type_traits>

namespace fixy::concurrent {

namespace detail::count_latch {

// The count of one group, or the word of the groups, on a line of its own.
struct alignas(64) CountLine {
    ::fixy::futex::FutexWord remaining{0};
    const unsigned char pad_after_remaining[60]{};
};

// The bit of the word of the groups that a waiter sets before it sleeps (the
// waits).  The count of the groups is at most 4096, so it never reaches the bit.
inline constexpr std::uint32_t parked_bit = std::uint32_t{1} << 31;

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

// The one builder of a latch: mint_count_latch calls it (the scope of a latch).
class ScopeDoor;

}  // namespace detail::count_latch

template <class Policy, std::size_t MaxArrivals, ::foundation::brand::IsBrand Brand>
    requires WaitPolicy<Policy> && (MaxArrivals > 0) && (MaxArrivals <= 4096)
class[[= ::foundation::transfer::synchronized{}]] CountLatch
    : public ::foundation::Pinned<CountLatch<Policy, MaxArrivals, Brand>> {
public:
    using policy_type = Policy;
    using brand_type = Brand;
    static constexpr std::size_t max_arrivals = MaxArrivals;

    // The right of one slot to arrive (the scope of a latch).  Only the latch
    // builds an arrival, so an arrival is a proof of its latch
    // (foundation/Transfer.h).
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
        // shards).  The arrival ends here, and the proof says so.  Complexity:
        // one step of the count of the group, and one of the count of the groups
        // for the last arrival of a group.
        template <class Ctx>
            requires CtxFitsBarrier<Ctx, Policy>
        auto arrive(Ctx const& ctx) && noexcept -> ::foundation::EndProof<Arrival> {
            latch_->arrive_(ctx, slot_);
            latch_.unbind();
            return {};
        }
    };

    // The arrivals of the slots of a latch, in the order of the slots.
    using Arrivals = ::foundation::core::FixedList<Arrival, MaxArrivals>;

    // The count of the arrivals and of the groups of the shape.
    [[nodiscard]] constexpr std::uint32_t arrivals() const noexcept { return shape_.arrivals(); }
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

    // The key of the scope door, which only mint_count_latch calls.  The two doors
    // below take it.  So they need no friend, and the door check of
    // foundation/Transfer.h reads them.
    using ScopeKey = ::foundation::algebra::grade_key<detail::count_latch::ScopeDoor>;

    // A latch of groups of the sizes that group_sizes gives (the shards).
    // Each size is above zero, and the sizes sum to at most MaxArrivals.
    // Complexity: linear in the arrivals.
    CountLatch(ScopeKey const& /*key*/, ::foundation::core::View<std::uint32_t const> group_sizes) noexcept
        : shape_{group_sizes} {
        for (std::uint32_t group = 0; group < shape_.groups(); ++group) {
            groups_[group].remaining.store_release(shape_.size_of(group));
        }
        open_.remaining.store_release(shape_.groups());
    }

    // The arrival of each slot.  The scope door calls it one time for a latch.
    // Complexity: linear in the arrivals.
    [[nodiscard]] Arrivals arrivals_of_each_slot(ScopeKey const& /*key*/) noexcept {
        Arrivals arrivals{};
        for (std::uint32_t slot = 0; slot < shape_.arrivals(); ++slot) {
            static_cast<void>(
                arrivals.append(Arrival{*this, BarrierSlot{slot}}).expect("a latch has at most MaxArrivals slots"));
        }
        return arrivals;
    }

private:
    // True when the word of the groups counts none, with or without a waiter
    // that sleeps.
    [[nodiscard]] static constexpr bool is_zero_(std::uint32_t word) noexcept {
        return (word & ~detail::count_latch::parked_bit) == 0;
    }

    // The step of the count of the group of the slot, and of the count of the
    // groups for the last arrival of a group (the shards).  A step past zero
    // cannot occur: each slot has one arrival, and each arrival steps one time.
    // After the step that opens the latch, the arrival reads no member (the last
    // touch), so it takes the address of the word before that step.
    template <class Ctx>
    void arrive_(Ctx const& ctx, BarrierSlot slot) noexcept {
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
    detail::count_latch::Shape<MaxArrivals> const shape_;
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
};

namespace detail::count_latch {

// What a body of the scope of a latch gives.
template <class Body, class Latch>
using body_result_t = ::foundation::linear::lent_result_t<Body&&, Latch&, typename Latch::Arrivals>;

// A body of the scope of a latch: it takes the latch by reference and its
// arrivals by value, it does not throw, and it passes the gates of a frame
// (FrameGates of foundation/core/DoorGates.h).
template <class Body, class Latch>
concept ScopeBody = ::foundation::linear::LentNothrowCall<Body&&, Latch&, typename Latch::Arrivals>
                 && ::foundation::core::FrameGates<Body>;

// Such a body whose result leaves the scope: void, or a value that holds no
// borrow of the scope and no value of its brand.
template <class Body, class Latch, class Brand>
concept BodyLeavesScope =
    ScopeBody<Body, Latch> && ::foundation::core::FrameResult<body_result_t<Body, Latch>, Brand>
    && ::foundation::core::ChoicePayload<::foundation::core::body_value_t<body_result_t<Body, Latch>>>;

class ScopeDoor final : ::foundation::NoObject<ScopeDoor> {
public:
    // Builds the latch, calls the body with it and with its arrivals, waits until
    // it is open, and gives the value of the body.  Each call site has its own
    // brand, so it has its own instance, and the inline mark copies no code.
    template <class Latch, class Ctx, class Body>
    [[nodiscard]] CRUCIBLE_INLINE static ::foundation::core::body_value_t<body_result_t<Body, Latch>>
    run(Ctx const& ctx, ::foundation::core::View<std::uint32_t const> group_sizes, Body&& body) noexcept {
        typename Latch::ScopeKey const key{};
        Latch latch{key, group_sizes};
        if constexpr (std::is_void_v<body_result_t<Body, Latch>>) {
            ::foundation::linear::call_lent(static_cast<Body&&>(body), latch, latch.arrivals_of_each_slot(key));
            latch.wait(ctx);
            return ::foundation::core::Unit{};
        } else {
            ::foundation::core::body_value_t<body_result_t<Body, Latch>> value =
                ::foundation::linear::call_lent(static_cast<Body&&>(body), latch, latch.arrivals_of_each_slot(key));
            latch.wait(ctx);
            return value;
        }
    }
};

}  // namespace detail::count_latch

// A context and a body that fit the scope of a latch: the context can wait by
// the policy, and the body fits the scope.
template <class Ctx, class Policy, class Body, class Latch, class Brand>
concept CtxFitsCountLatch = CtxFitsWaitPolicy<Ctx, Policy> && detail::count_latch::BodyLeavesScope<Body, Latch, Brand>;

// Builds a latch of groups of the sizes that group_sizes gives, calls
// body(latch, arrivals) one time, waits until each slot arrived, and gives the
// value of the body, or Unit (the scope of a latch).  Each size is above zero, and
// the sizes sum to at most MaxArrivals.  The pack Refused takes each explicit
// template argument after the two named ones and refuses it, so no caller names
// the brand of the scope.  Complexity: linear in the arrivals.
template <class Policy, std::size_t MaxArrivals, class... Refused, class Ctx, class Body,
          ::foundation::brand::IsBrand Fresh = CRUCIBLE_SCOPE_BRAND>
    requires ::foundation::core::NamesNoArgument<Refused...>
          && CtxFitsCountLatch<Ctx, Policy, Body, CountLatch<Policy, MaxArrivals, Fresh>, Fresh>
[[nodiscard]] CRUCIBLE_INLINE ::foundation::core::scope_result_t<
    Fresh,
    ::foundation::core::body_value_t<detail::count_latch::body_result_t<Body, CountLatch<Policy, MaxArrivals, Fresh>>>>
mint_count_latch(Ctx const& ctx, ::foundation::core::View<std::uint32_t const> group_sizes, Body&& body) noexcept {
    return detail::count_latch::ScopeDoor::run<CountLatch<Policy, MaxArrivals, Fresh>>(ctx, group_sizes,
                                                                                       static_cast<Body&&>(body));
}

// A body that does not fit the scope binds to this overload, so the refusal gives
// the reasons.
template <class Policy, std::size_t MaxArrivals, class... Refused, class Ctx, class Body,
          ::foundation::brand::IsBrand Fresh = CRUCIBLE_SCOPE_BRAND>
    requires ::foundation::core::NamesNoArgument<Refused...> && CtxFitsWaitPolicy<Ctx, Policy>
              && (!detail::count_latch::BodyLeavesScope<Body, CountLatch<Policy, MaxArrivals, Fresh>, Fresh>)
void mint_count_latch(Ctx const& ctx, ::foundation::core::View<std::uint32_t const> group_sizes, Body&& body) =
    delete("mint_count_latch: the body does not fit the scope of the latch.  It takes the latch by reference and the "
           "arrivals by value, and it is noexcept.  It holds no linear value, and no capture of it can store a borrow "
           "outside the call.  Its result holds no arrival and no borrow, because the latch ends with the call");

}  // namespace fixy::concurrent
