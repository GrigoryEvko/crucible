#pragma once

// A phaser: a barrier of phases for a group whose members join and leave
// between phases, as the phaser of Habanero Java gives it (Shirako, Peixotto,
// Sarkar and Scherer, ICS 2008).  A training step whose set of workers
// changes from step to step waits on it.
//
//   Phaser<Policy, MaxParties> phaser{shard_sizes};
//   auto seat = phaser.claim_seat(slot);      // an Option, one for each first party
//   seat.arrive_and_wait(ctx);                // the end of one phase
//   auto child = seat.split();                // a new party in the phase of seat
//   std::move(seat).arrive_and_leave(ctx);    // the last phase of a party
//
// Shards
//   The caller gives the count of the first parties of each shard, such as
//   the workers of one L3 group, and the first parties of a shard take
//   contiguous slots.  Each shard has one word on a line of its own: the
//   count of its parties in the high half and the count of its arrivals in
//   the phase in the low half.  The phaser has one more word of the same form
//   for the shards: the count of the shards with a party, and the count of the
//   shards whose parties each arrived.  So the parties of a shard share one
//   line, and each shard touches the line of the shards one time in each
//   phase.
//
// Phase
//   An arrival adds one to the arrivals of its shard.  The arrival that makes
//   the arrivals equal to the parties completes the shard: it clears the
//   arrivals of the shard, and it adds one to the arrivals of the shards.
//   The shard that completes the shards clears their arrivals and stores the
//   next phase into the phase word of the phaser and then into the release
//   word of each shard, which the parties of the shard wait on.  So a release
//   moves one line for each shard, and no line that all the parties spin on.
//   Each party of a shard arrived before its shard completes, and no party
//   arrives for the next phase before the release word of its shard moves,
//   so no step of the next phase meets a count of this one.
//
// Join and leave
//   split gives a new party in the shard of its seat and in the phase of its
//   seat, and it adds one to the parties of the shard.  The seat has not
//   arrived in the phase, so its shard cannot complete during the split.  The
//   new party arrives in the phase of its seat.  arrive_and_leave arrives in
//   the phase of the seat and ends the seat: it takes one from the parties of
//   its shard in place of one arrival, so the phase waits for it no more.  The
//   last party of a shard that leaves takes the shard out of the count of the
//   shards.  When no party is left, the phaser has ended.
//
// End of a seat
//   A seat is linear and owes a consume (foundation/Linear.h), and
//   arrive_and_leave is its one consumer.  The compiler refuses the drop door, a
//   seat that ends inside its Option and a seat with no name that arrives one
//   time.  The rule must-consume counts a named seat that a path leaves live, and
//   a seat with no name that the code discards.  Nothing sees a seat that ends in
//   a holder whose own && member returns early, in a member function with an
//   explicit object parameter by value, in a foundation::Locked or in a class with
//   scope_end_door.  No type sees a first slot that nobody claims.
//
// Life of a phaser
//   The party that completes the shards stores the release word of one shard after
//   the other, and it notifies the waiters of a shard after its store.  So a waiter
//   can return before the last store and the last notify.  The phaser must live
//   until each party returned from its last call, such as until the join of their
//   threads.
//
// Order
//   Each step is a read-modify-write with acquire and release order, and the
//   store of the phase has release order.  So the writes of each party before
//   its arrival happen before the reads of each party after its wait.
//
// Waits
//   arrive_and_wait is wait_for of fixy/concurrent/EventCount.h with the
//   Policy of the phaser, on the event count of the shard of the seat, and
//   the shard that completes the shards notifies the event count of each
//   shard when a waiter can park.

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

namespace detail::phaser {

// The halves of a word of a shard or of the shards (the shards): the parties
// in the high half and the arrivals in the low half.
inline constexpr std::uint64_t one_party = std::uint64_t{1} << 32;
inline constexpr std::uint64_t low_half = 0xffffffffULL;

[[nodiscard]] constexpr std::uint64_t parties_of(std::uint64_t word) noexcept { return word >> 32; }
[[nodiscard]] constexpr std::uint64_t arrivals_of(std::uint64_t word) noexcept { return word & low_half; }

// The word of one shard, or of the shards, on a line of its own.
struct alignas(64) CountLine {
    ::foundation::core::Atomic<std::uint64_t> word{0};
    const unsigned char pad_after_word[56]{};
};

// The phase word, on a line of its own.
struct alignas(64) PhaseLine {
    ::foundation::core::Atomic<std::uint32_t> phase{0};
    const unsigned char pad_after_phase[60]{};
};

// The shape of a phaser: the shard of each first slot, the count of the
// first parties of each shard, and the counts of the first parties and of
// the shards.  The phaser holds it as a const member.
template <std::size_t MaxParties>
class Shape {
public:
    // The shape of shards of the sizes that sizes gives.  Each size is above
    // zero, and the sizes sum to at most MaxParties.  Complexity: linear in
    // the parties.
    explicit Shape(::foundation::core::View<std::uint32_t const> sizes) noexcept {
        CRUCIBLE_PRE(sizes.size() > 0 && sizes.size() <= MaxParties);
        for (std::uint32_t const size : sizes) {
            CRUCIBLE_PRE(size > 0 && size <= MaxParties - parties_);
            shard_size_[shards_] = size;
            for (std::uint32_t local = 0; local < size; ++local) {
                slot_shard_[parties_ + local] = shards_;
            }
            parties_ += size;
            ++shards_;
        }
    }

    // The shard of a first slot below the count of the first parties, and
    // the first parties of a shard below the count of the shards.
    [[nodiscard]] constexpr std::uint32_t shard_of(std::uint32_t slot) const noexcept { return slot_shard_[slot]; }
    [[nodiscard]] constexpr std::uint32_t size_of(std::uint32_t shard) const noexcept { return shard_size_[shard]; }
    [[nodiscard]] constexpr std::uint32_t parties() const noexcept { return parties_; }
    [[nodiscard]] constexpr std::uint32_t shards() const noexcept { return shards_; }

private:
    std::uint32_t slot_shard_[MaxParties]{};
    std::uint32_t shard_size_[MaxParties]{};
    std::uint32_t parties_ = 0;
    std::uint32_t shards_ = 0;
};

// How a party ends its phase.
enum class Arrive : std::uint8_t {
    stay,
    leave,
};

}  // namespace detail::phaser

template <class Policy, std::size_t MaxParties>
    requires WaitPolicy<Policy> && (MaxParties > 0) && (MaxParties <= 4096)
class[[= ::foundation::transfer::synchronized{}]] Phaser : public ::foundation::Pinned<Phaser<Policy, MaxParties>> {
public:
    using policy_type = Policy;
    static constexpr std::size_t max_parties = MaxParties;

    // The seat of one party: its shard, its phase and the binding of its
    // phaser.  Only the phaser and a seat build a seat, so a seat is a proof
    // of its phaser (foundation/Transfer.h).
    class [[nodiscard]][[= ::foundation::linear::linear{}]][[= ::foundation::linear::owes_consume{}]]
                       [[= ::foundation::linear::authority{}]][[= ::foundation::transfer::not_shareable{}]] Seat final {
        ::foundation::ChannelBinding<Phaser> phaser_;
        std::uint32_t shard_ = 0;
        std::uint32_t phase_ = 0;

        constexpr Seat(Phaser& phaser, std::uint32_t shard, std::uint32_t phase) noexcept
            : phaser_{phaser, ::foundation::BindingKey<Phaser>{}}, shard_{shard}, phase_{phase} {}
        friend class Phaser;

    public:
        Seat(Seat const&) = delete("a seat is the one right of its party to arrive");
        Seat& operator=(Seat const&) = delete("a seat is the one right of its party to arrive");
        [[nodiscard]] constexpr Seat(Seat&&) noexcept = default;
        Seat& operator=(Seat&&) = delete("a seat binds one phaser for its life");
        ~Seat() = default;

        // The phase that the party is in: the count of the phases that it
        // ended.
        [[nodiscard]] constexpr std::uint32_t phase() const noexcept { return phase_; }

        // A new party in the shard and in the phase of this seat (the join
        // and leave).
        [[nodiscard]] Seat split() & noexcept {
            phaser_->join_(shard_);
            return Seat{*phaser_, shard_, phase_};
        }
        Seat split() && = delete("this seat ends with the expression, and the phaser still counts its party.  Give the "
                                 "seat a name, and end it with arrive_and_leave");

        // Arrives in the phase of the seat, and waits until each party of
        // the phase arrived or left (the phase).
        template <class Ctx>
            requires CtxFitsBarrier<Ctx, Policy>
        void arrive_and_wait(Ctx const& ctx) & noexcept {
            phaser_->arrive_(ctx, shard_, phase_, detail::phaser::Arrive::stay);
            phaser_->wait_phase_(ctx, shard_, phase_ + 1);
            ++phase_;
        }
        template <class Ctx>
        void arrive_and_wait(Ctx const& ctx) && = delete("this seat ends with the expression, and the phaser still "
                                                         "counts its party.  Give the seat a name, or end it with "
                                                         "arrive_and_leave");

        // Arrives in the phase of the seat and leaves the phaser (the join
        // and leave).  The seat ends here, and the call does not wait.
        template <class Ctx>
            requires CtxFitsBarrier<Ctx, Policy>
        void arrive_and_leave(Ctx const& ctx) && noexcept {
            phaser_->arrive_(ctx, shard_, phase_, detail::phaser::Arrive::leave);
            phaser_.unbind();
        }
    };

    // A phaser of shards with the counts of first parties that shard_sizes
    // gives (the shards).  Each count is above zero, and the counts sum to at
    // most MaxParties.  Complexity: linear in the parties.
    explicit Phaser(::foundation::core::View<std::uint32_t const> shard_sizes) noexcept : shape_{shard_sizes} {
        for (std::uint32_t shard = 0; shard < shape_.shards(); ++shard) {
            shards_[shard].word.store_release(std::uint64_t{shape_.size_of(shard)} * detail::phaser::one_party);
        }
        top_.word.store_release(std::uint64_t{shape_.shards()} * detail::phaser::one_party);
    }

    // The seat of a first party, or no seat when the slot is past the first
    // parties or its seat was claimed before.  A claim door: one exchange of
    // the claim word of the slot makes the seat, and only the thread of the
    // seat arrives for it after it.
    [[nodiscard]] ::foundation::core::Option<Seat> claim_seat(BarrierSlot slot) & noexcept {
        if (slot.raw() >= shape_.parties()) return ::foundation::core::none;
        if (claimed_[slot.raw()].exchange_acq_rel(1) != 0) return ::foundation::core::none;
        return ::foundation::core::Option<Seat>::some(Seat{*this, shape_.shard_of(slot.raw()), 0});
    }
    // A seat binds its phaser, so a phaser that is a temporary gives no seat:
    // it ends at the end of the full expression, before an arrival.
    void claim_seat(BarrierSlot slot) && = delete("a seat of a temporary phaser dangles at the end of the full "
                                                  "expression");

    // The phase that the phaser is in, with acquire order.
    [[nodiscard]] std::uint32_t phase() const noexcept { return phase_.phase.load_acquire(); }

    // True when no party is left (the join and leave).
    [[nodiscard]] bool has_ended() const noexcept { return detail::phaser::parties_of(top_.word.load_acquire()) == 0; }

private:
    // A new party in the shard.  The shard has a party that has not arrived,
    // so it cannot complete during the step.
    void join_(std::uint32_t shard) noexcept {
        std::uint64_t const before = shards_[shard].word.fetch_add_acq_rel(detail::phaser::one_party);
        CRUCIBLE_FATAL_INVARIANT(detail::phaser::parties_of(before) != 0);
    }

    // The arrival of a party in the phase (the phase, and the join and
    // leave).
    template <class Ctx>
    void arrive_(Ctx const& ctx, std::uint32_t shard, std::uint32_t phase, detail::phaser::Arrive kind) noexcept {
        namespace ph = detail::phaser;
        ::foundation::core::Atomic<std::uint64_t>& word = shards_[shard].word;
        std::uint64_t arrived = 0;
        std::uint64_t parties = 0;
        if (kind == ph::Arrive::stay) {
            std::uint64_t const before = word.fetch_add_acq_rel(1);
            arrived = ph::arrivals_of(before) + 1;
            parties = ph::parties_of(before);
        } else {
            std::uint64_t const before = word.fetch_sub_acq_rel(ph::one_party);
            arrived = ph::arrivals_of(before);
            parties = ph::parties_of(before) - 1;
        }
        // A party arrives one time in each phase, so the arrivals never pass
        // the parties.
        CRUCIBLE_FATAL_INVARIANT(arrived <= parties);
        if (parties == 0) {
            // The last party of the shard left: the shard leaves the count of
            // the shards.
            std::uint64_t const top_before = top_.word.fetch_sub_acq_rel(ph::one_party);
            std::uint64_t const top_parties = ph::parties_of(top_before) - 1;
            std::uint64_t const top_arrived = ph::arrivals_of(top_before);
            if (top_parties != 0 && top_arrived == top_parties) complete_phase_(ctx, phase, top_arrived);
            return;
        }
        if (arrived != parties) return;
        static_cast<void>(word.fetch_sub_acq_rel(arrived));
        std::uint64_t const top_before = top_.word.fetch_add_acq_rel(1);
        if (ph::arrivals_of(top_before) + 1 == ph::parties_of(top_before)) {
            complete_phase_(ctx, phase, ph::arrivals_of(top_before) + 1);
        }
    }

    // Clears the arrivals of the shards, stores the next phase into the
    // phase word and into the release word of each shard, and wakes the
    // parties of each shard (the phase).  Complexity: linear in the shards.
    template <class Ctx>
    void complete_phase_(Ctx const& ctx, std::uint32_t phase, std::uint64_t arrived) noexcept {
        static_cast<void>(top_.word.fetch_sub_acq_rel(arrived));
        phase_.phase.store_release(phase + 1);
        for (std::uint32_t shard = 0; shard < shape_.shards(); ++shard) {
            release_[shard].phase.store_release(phase + 1);
            if constexpr (Policy::should_park) {
                shard_events_[shard].notify_all(ctx);
            }
        }
        if constexpr (!Policy::should_park) {
            static_cast<void>(ctx);
        }
    }

    // Waits until the release word of the shard reaches the phase.
    template <class Ctx>
    void wait_phase_(Ctx const& ctx, std::uint32_t shard, std::uint32_t phase) noexcept {
        detail::phaser::PhaseLine const& release = release_[shard];
        wait_for<Policy>(ctx, shard_events_[shard], [&release, phase]() noexcept {
            return detail::barrier::has_reached(release.phase.load_acquire(), phase);
        });
    }

    // The word of each shard and of the shards, the phase word, the release
    // word of each shard, the claim of each first slot and the event count of
    // each shard.  The shape is const.
    detail::phaser::CountLine shards_[MaxParties]{};
    detail::phaser::CountLine top_{};
    detail::phaser::PhaseLine phase_{};
    detail::phaser::PhaseLine release_[MaxParties]{};
    ::foundation::core::Atomic<std::uint32_t> claimed_[MaxParties]{};
    EventCount shard_events_[MaxParties]{};
    detail::phaser::Shape<MaxParties> const shape_;
};

}  // namespace fixy::concurrent
