#pragma once

// A phaser: a barrier of phases for a group whose members join and leave
// between phases, as the phaser of Habanero Java gives it (Shirako, Peixotto,
// Sarkar and Scherer, ICS 2008).  A training step whose set of workers
// changes from step to step waits on it.
//
//   auto work = [&](BesideIndex index, auto seat, auto const& own_ctx) noexcept {
//       seat.arrive_and_wait(own_ctx);                       // the end of one phase
//       auto child = seat.split();                           // a new party in the phase of seat
//       ...                                                  // child arrives and leaves
//       return std::move(seat).arrive_and_leave(own_ctx);    // the last phase of a party
//   };
//   mint_phaser<Policy, MaxParties>(shard_sizes, [&](auto& phaser, auto seats) noexcept {
//       run_beside_rights(ctx, options, std::move(seats), work, []() noexcept {}).match(...);
//   });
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
// Seats
//   A seat is the right of one party to arrive.  mint_phaser gives its body the
//   phaser and one seat for each first party (the scope of
//   fixy/concurrent/SlotScope.h).
//
//   The type of a seat counts the splits between a first party and its party.  So
//   a child has the doors of its parent and a type of its own.  A thread that
//   holds a seat makes only seats of later generations from it.  Thus no proof of
//   a child, of a child of that child or of any later one is a proof of the seat
//   that the thread holds (foundation/EndProof.h).
//
//   Each generation is one more class for the compiler.  Two children of one seat
//   have one type, so a loop that splits one seat makes one class.  The code
//   writes each generation, so the depth is fixed when the program compiles.  A
//   loop cannot put a child in the place of its parent.  A template that calls
//   itself with each child stops at the depth limit of the compiler (900).
//
// End of a seat
//   arrive_and_leave is the one consumer of a seat, and it gives the EndProof of
//   the seat (the end of a right of fixy/concurrent/SlotScope.h).  A seat with no
//   name that arrives and waits, or that splits, does not compile.
//
// Life of a phaser
//   The party that completes a phase stores the release word of one shard after
//   the other, and it notifies the waiters of a shard after its store.  So
//   another party can return and leave before the last notify.  A party that
//   stays keeps the phaser alive with its seat.  A party that leaves has no seat,
//   so it counts itself as a finishing leaver before its first store, and its last
//   touch of the phaser takes it out of that count.  A leave that completes no
//   phase ends at its step on the word of its shard or of the shards.
//
//   has_ended is true when no party is left and no leaver finishes a phase.  So
//   no party touches the phaser after has_ended gave true.
//
//   The phaser lives in the frame of its mint until the body returns, and the mint
//   waits for no party.  run_beside_rights joins each thread that holds a seat
//   before the body returns.  A body that gives a seat to a thread that it does
//   not join waits until has_ended is true.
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
#include <fixy/concurrent/SlotScope.h>
#include <fixy/os/Futex.h>

#include <foundation/Brand.h>
#include <foundation/ByteSeal.h>
#include <foundation/ChannelBinding.h>
#include <foundation/EndProof.h>
#include <foundation/Linear.h>
#include <foundation/Pinned.h>
#include <foundation/Platform.h>
#include <foundation/Transfer.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/DoorGates.h>
#include <foundation/core/List.h>
#include <foundation/core/Region.h>
#include <foundation/core/ScopeMint.h>
#include <foundation/effects/Ctx.h>

#include <cstddef>
#include <cstdint>

namespace fixy::concurrent {

// How a party joined its phaser: as a first party, or through a count of splits, one
// for each generation between a first party and the party (the seats).
enum class PartyJoin : std::uint32_t {
    first = 0,
};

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

// A phase word, on a line of its own: the release word of a shard.
struct alignas(64) PhaseLine {
    ::foundation::core::Atomic<std::uint32_t> phase{0};
    const unsigned char pad_after_phase[60]{};
};

// The phase word of the phaser and the count of the finishing leavers, on one
// line, because only the party that completes a phase writes them (the life of a
// phaser).
struct alignas(64) CompletionLine {
    ::foundation::core::Atomic<std::uint32_t> phase{0};
    ::foundation::core::Atomic<std::uint32_t> finishing_leavers{0};
    const unsigned char pad_after_leavers[56]{};
};

// How a party ends its phase.
enum class Arrive : std::uint8_t {
    stay,
    leave,
};

// The join of the child of a party.
[[nodiscard]] consteval PartyJoin join_of_child(PartyJoin parent) noexcept {
    return static_cast<PartyJoin>(static_cast<std::uint32_t>(parent) + 1);
}

}  // namespace detail::phaser

template <class Policy, std::size_t MaxParties, ::foundation::brand::IsBrand Brand>
    requires WaitPolicy<Policy> && detail::slot_scope::SlotCount<MaxParties>
class[[= ::foundation::transfer::synchronized{}]] Phaser
    : public ::foundation::Pinned<Phaser<Policy, MaxParties, Brand>> {
public:
    using policy_type = Policy;
    using brand_type = Brand;
    static constexpr std::size_t max_parties = MaxParties;

    // The seat of one party: its shard, its phase and the binding of its
    // phaser.  Only the phaser and a seat build a seat, so a seat is a proof
    // of its phaser (foundation/Transfer.h).  The class names the generation of
    // the party (the seats).
    template <PartyJoin How>
    class [[nodiscard]][[= ::foundation::linear::linear{}]][[= ::foundation::linear::owes_consume{}]]
                       [[= ::foundation::linear::authority{}]][[= ::foundation::transfer::not_shareable{}]]
        PartySeat final {
        ::foundation::ChannelBinding<Phaser> phaser_;
        std::uint32_t shard_ = 0;
        std::uint32_t phase_ = 0;

        constexpr PartySeat(Phaser& phaser, std::uint32_t shard, std::uint32_t phase) noexcept
            : phaser_{phaser, ::foundation::BindingKey<Phaser>{}}, shard_{shard}, phase_{phase} {}
        friend class Phaser;
        template <PartyJoin>
        friend class PartySeat;

    public:
        PartySeat(PartySeat const&) = delete("a seat is the one right of its party to arrive");
        PartySeat& operator=(PartySeat const&) = delete("a seat is the one right of its party to arrive");
        [[nodiscard]] constexpr PartySeat(PartySeat&&) noexcept = default;
        PartySeat& operator=(PartySeat&&) = delete("a seat binds one phaser for its life");
        ~PartySeat() = default;

        // The phase that the party is in: the count of the phases that it
        // ended.
        [[nodiscard]] constexpr std::uint32_t phase() const noexcept { return phase_; }

        // The seat of a party that a split of this seat gives.
        using Child = PartySeat<detail::phaser::join_of_child(How)>;

        // A new party in the shard and in the phase of this seat (the join
        // and leave).
        [[nodiscard]] Child split() & noexcept {
            phaser_->join_(shard_);
            return Child{*phaser_, shard_, phase_};
        }
        Child split() && = delete("this seat ends with the expression, and the phaser still counts its party.  Give "
                                  "the seat a name, and end it with arrive_and_leave");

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
        // and leave).  The seat ends here, and the proof says so.  The call does
        // not wait.
        template <class Ctx>
            requires CtxFitsBarrier<Ctx, Policy>
        auto arrive_and_leave(Ctx const& ctx) && noexcept -> ::foundation::EndProof<PartySeat> {
            phaser_->arrive_(ctx, shard_, phase_, detail::phaser::Arrive::leave);
            phaser_.unbind();
            return {};
        }
    };

    // The seat of a first party, and the seats of the first parties of a phaser in
    // the order of the slots.
    using Seat = PartySeat<PartyJoin::first>;
    using Rights = ::foundation::core::FixedList<Seat, MaxParties>;

    // The phase that the phaser is in, with acquire order.
    [[nodiscard]] std::uint32_t phase() const noexcept { return completion_.phase.load_acquire(); }

    // True when no party is left and no leaver finishes a phase, each with acquire
    // order (the life of a phaser).  It reads the parties first.  A leaver counts
    // itself in before the parties of its phase can leave, so a read of no party
    // sees each leaver that still finishes.
    [[nodiscard]] bool has_ended() const noexcept {
        return detail::phaser::parties_of(top_.word.load_acquire()) == 0
            && completion_.finishing_leavers.load_acquire() == 0;
    }

    // A phaser of shards with the counts of first parties that shard_sizes
    // gives (the shards).  Only the scope of the phaser calls it.  Each count is
    // above zero, and the counts sum to at most MaxParties.  Complexity: linear in
    // the parties.
    Phaser(detail::slot_scope::ScopeKey const& /*key*/,
           ::foundation::core::View<std::uint32_t const> shard_sizes) noexcept
        : shape_{shard_sizes} {
        for (std::uint32_t shard = 0; shard < shape_.groups(); ++shard) {
            shards_[shard].word.store_release(std::uint64_t{shape_.size_of(shard)} * detail::phaser::one_party);
        }
        top_.word.store_release(std::uint64_t{shape_.groups()} * detail::phaser::one_party);
    }

    // The seat of each first party.  The scope calls it one time for a phaser.
    // Complexity: linear in the parties.
    [[nodiscard]] Rights rights_of_each_slot(detail::slot_scope::ScopeKey const& /*key*/) noexcept {
        Rights seats{};
        for (std::uint32_t slot = 0; slot < shape_.slots(); ++slot) {
            static_cast<void>(seats.append(Seat{*this, shape_.group_of(slot), 0})
                                  .expect("a phaser has at most MaxParties first parties"));
        }
        return seats;
    }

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
            if (top_parties != 0 && top_arrived == top_parties) complete_phase_(ctx, phase, top_arrived, kind);
            return;
        }
        if (arrived != parties) return;
        static_cast<void>(word.fetch_sub_acq_rel(arrived));
        std::uint64_t const top_before = top_.word.fetch_add_acq_rel(1);
        if (ph::arrivals_of(top_before) + 1 == ph::parties_of(top_before)) {
            complete_phase_(ctx, phase, ph::arrivals_of(top_before) + 1, kind);
        }
    }

    // Clears the arrivals of the shards, stores the next phase into the
    // phase word and into the release word of each shard, and wakes the
    // parties of each shard (the phase).  A party that leaves is a finishing
    // leaver from before the first release word to its last touch (the life of a
    // phaser).  Complexity: linear in the shards.
    template <class Ctx>
    void complete_phase_(Ctx const& ctx, std::uint32_t phase, std::uint64_t arrived,
                         detail::phaser::Arrive kind) noexcept {
        bool const is_leaver = kind == detail::phaser::Arrive::leave;
        if (is_leaver) static_cast<void>(completion_.finishing_leavers.fetch_add_acq_rel(1));
        static_cast<void>(top_.word.fetch_sub_acq_rel(arrived));
        completion_.phase.store_release(phase + 1);
        for (std::uint32_t shard = 0; shard < shape_.groups(); ++shard) {
            release_[shard].phase.store_release(phase + 1);
            if constexpr (Policy::should_park) {
                shard_events_[shard].notify_all(ctx);
            }
        }
        if constexpr (!Policy::should_park) {
            static_cast<void>(ctx);
        }
        if (is_leaver) static_cast<void>(completion_.finishing_leavers.fetch_sub_acq_rel(1));
    }

    // Waits until the release word of the shard reaches the phase.
    template <class Ctx>
    void wait_phase_(Ctx const& ctx, std::uint32_t shard, std::uint32_t phase) noexcept {
        detail::phaser::PhaseLine const& release = release_[shard];
        wait_for<Policy>(ctx, shard_events_[shard], [&release, phase]() noexcept {
            return detail::barrier::has_reached(release.phase.load_acquire(), phase);
        });
    }

    // The word of each shard and of the shards, the phase word with the count of
    // the finishing leavers, and the release word and the event count of each shard.
    // The shape is const.  The byte seal lets no image of bytes start a phaser,
    // whose seats no mint gave (foundation/ByteSeal.h).
    detail::phaser::CountLine shards_[MaxParties]{};
    detail::phaser::CountLine top_{};
    detail::phaser::CompletionLine completion_{};
    detail::phaser::PhaseLine release_[MaxParties]{};
    EventCount shard_events_[MaxParties]{};
    detail::slot_scope::Groups<MaxParties> const shape_;
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
};

// Builds a phaser of shards with the counts of first parties that shard_sizes
// gives, calls body(phaser, seats) one time, and gives the value of the body, or
// Unit (the seats).  Each count is above zero, and the counts sum to at most
// MaxParties.  The pack Refused takes each explicit template argument after the
// two named ones and refuses it, so no caller names the brand of the scope.
// Complexity: linear in the parties.
template <class Policy, std::size_t MaxParties, class... Refused, class Body,
          ::foundation::brand::IsBrand Fresh = CRUCIBLE_SCOPE_BRAND>
    requires ::foundation::core::NamesNoArgument<Refused...>
          && detail::slot_scope::BodyLeavesScope<Body, Phaser<Policy, MaxParties, Fresh>>
[[nodiscard]] CRUCIBLE_INLINE detail::slot_scope::scope_value_t<Body, Phaser<Policy, MaxParties, Fresh>>
mint_phaser(::foundation::core::View<std::uint32_t const> shard_sizes, Body&& body) noexcept {
    return detail::slot_scope::ScopeDoor::run<Phaser<Policy, MaxParties, Fresh>>(shard_sizes,
                                                                                 static_cast<Body&&>(body));
}

// A body that does not fit the scope binds to this overload, so the refusal gives
// the reasons.
template <class Policy, std::size_t MaxParties, class... Refused, class Body,
          ::foundation::brand::IsBrand Fresh = CRUCIBLE_SCOPE_BRAND>
    requires ::foundation::core::NamesNoArgument<Refused...>
              && (!detail::slot_scope::BodyLeavesScope<Body, Phaser<Policy, MaxParties, Fresh>>)
void mint_phaser(::foundation::core::View<std::uint32_t const> shard_sizes,
                 Body&& body) = delete("mint_phaser: " CRUCIBLE_SLOT_SCOPE_BODY_REFUSAL);

}  // namespace fixy::concurrent
