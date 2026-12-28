#pragma once

// Two barriers for a fixed group of participants, with one interface:
//   TreeBarrier     the tree barrier of Mellor-Crummey and Scott (ACM TOCS
//                   9(1), 1991), shaped by the groups of the caller, such as
//                   the L3 groups of the host
//   CentralBarrier  one counter that each participant adds to, and one
//                   release word that the last arrival writes
//
//   auto work = [&](BesideIndex index, auto seat, auto const& own_ctx) noexcept {
//       seat.arrive_and_wait(own_ctx);                     // the end of one episode
//       return std::move(seat).arrive_and_end(own_ctx);    // the last episode of the group
//   };
//   mint_tree_barrier<Policy, MaxParticipants>(group_sizes, [&](auto& barrier, auto seats) noexcept {
//       run_beside_rights(ctx, options, std::move(seats), work, []() noexcept {}).match(...);
//   });
//
// Choice of a form
//   Pick the form by the count of the participants.  bench_barrier of a
//   Release build on luks-a (Zen 5, groups of 8) gives these ns for each
//   episode, as p50/p99:
//
//     participants   tree        central
//     2              130/220     160/350
//     4              310/451     311/531
//     5              411/551     361/631
//     8              901/1082    851/1452
//     16             1632/1923   1322/2234
//     32             2243/2854   1873/3355
//
//   The rows to 5 ran on fenced cores, and the rows from 8 on shared cores.
//   The tree has the lower p99 at each count, and the central counter has
//   the lower p50 from 5 to 32 participants.  So:
//     - Take the central counter for 5 to 32 participants when the mean time
//       of a step counts, such as a loop of many short steps.
//     - Take the tree when the slowest episode counts, such as a step that
//       waits for its last worker, and for fewer than 5 participants.
//     - Take the tree past 32 participants.  The central counter makes one
//       serial read-modify-write of one line for each participant, and the
//       tree makes one line move for each level.  The bench host gives no row
//       past 32, so this choice rests on that cost and not on a row.
//
// Shape
//   The caller gives the size of each group, and the participants of a group
//   take contiguous slots, the first group first.  Group g holds the slots
//   from the sum of the sizes before it.  The first slot of a group is its
//   leader.  So a caller that places the workers of one L3 group in one group
//   keeps the arrivals of a group on the lines of that group.
//
// Arrival tree
//   Inside a group, the member at local position l has the children at local
//   positions 4l + 1 to 4l + 4, as a heap with a fan-in of 4.  Over the
//   groups, the leader of group g has the leaders of groups 4g + 1 to 4g + 4
//   as children.  The leader of group 0, slot 0, is the root.  A fan-in of 4
//   bounds the transfers of the line of a parent: its children write one
//   line, and a parent of F children waits for F transfers of that line.
//
//   Each slot has one arrival line, with one word for each child: four words
//   for the children in its group, and four for the children leaders.  A child
//   arrives with a plain release store of the episode into its word of the
//   line of its parent, not with a read-modify-write.  A parent waits until
//   each word of its children holds the episode, and then it arrives at its
//   own parent.
//
// Release
//   The root stores the episode into the release word of the root.  Each
//   leader waits on that word, and then stores the episode into the release
//   word of its group, which the members of its group wait on.  So a release
//   moves one line for each group, and no line that all the participants
//   share.
//
// Episode
//   A seat counts the episodes of its slot.  Each word holds the last episode
//   that reached it, and a word only grows, so no word needs a reset between
//   episodes, and the barrier needs no sense reversal.  A test of an episode
//   reads the difference modulo 2^32, so the count can wrap.
//
// Waits and order
//   Each wait is wait_for of fixy/concurrent/EventCount.h with the Policy of
//   the barrier: Spin spins, and SpinThenPark spins for its budget and then
//   parks on an event count.  A child that arrives notifies the event count
//   of the group of its parent, the root notifies the count of the leaders,
//   and each leader notifies the count of its group after its release.  The
//   policy is a parameter of the type, so each participant notifies when a
//   waiter can park.  Each arrival and release store has release order and
//   each test has acquire order.  So the writes of each participant before
//   its arrival happen before the reads of each participant after its wait.
//
// Seats
//   A seat is the right of one participant to arrive at its slot.
//   mint_tree_barrier and mint_central_barrier give their body the barrier and
//   one seat for each slot (the scope of fixy/concurrent/SlotScope.h).  A seat
//   moves to the thread of its slot, and no two threads hold one slot.  A seat
//   binds its barrier, so the move of a seat leaves the source empty
//   (foundation/ChannelBinding.h).  A participant that never arrives holds each
//   other participant in its wait: the barrier is for a fixed group.  A group
//   whose members change between phases takes the phaser of
//   fixy/concurrent/Phaser.h.
//
// End of a seat
//   arrive_and_end is the one consumer of a seat (the end of a right of
//   fixy/concurrent/SlotScope.h).  It arrives in the last episode, waits for it,
//   ends the seat and gives its EndProof.  A seat with no name that arrives one
//   time does not compile.  No type sees a seat that ends an episode too early.
//
//   Each participant ends its seat in the same episode.  So a loop that learns
//   only after an episode that it must stop goes through one episode more, and
//   each participant ends its seat in that one.
//
// Life of a barrier
//   Each participant can touch the barrier last.  A waiter reads a release word
//   until its call returns, and the participant that stores this word notifies
//   the waiters after the store.  So no step of an episode is its last touch.
//
//   The barrier lives in the frame of its mint until the body returns.
//   run_beside_rights joins each thread that holds a seat before the body
//   returns, so each participant returned from its last call by then.  The mint
//   waits for no participant.  So a body gives no seat to a thread that it does
//   not join, such as a thread of a foreign library.
//
// Cost
//   An episode moves each arrival line one time to its parent and each
//   release line one time to each member of its group.
//
// Central counter
//   Each participant of CentralBarrier adds one to the counter with an
//   acquire-release fetch_add.  The participant that brings the counter to
//   the count of the participants stores zero into the counter, and then it
//   stores the episode into the release word, each with release order.  Each
//   other participant waits until the release word reaches its episode, with
//   acquire order.  No participant adds for the next episode before it sees
//   the release word, so the store of zero happens before each add of the
//   next episode.  The seats, the episodes and the waits are those of the
//   tree, with one event count for the barrier.  The groups of the shape
//   only give the count of the participants.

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
#include <foundation/algebra/Graded.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/DoorGates.h>
#include <foundation/core/Id.h>
#include <foundation/core/List.h>
#include <foundation/core/Region.h>
#include <foundation/core/ScopeMint.h>
#include <foundation/effects/Ctx.h>

#include <cstddef>
#include <cstdint>

namespace fixy::concurrent {

struct BarrierSlotTag final {};

// The slot of a participant of a barrier, from 0 to the count of the
// participants less one (the shape).
using BarrierSlot = ::foundation::core::Id<BarrierSlotTag, std::uint32_t>;

// A context that the waits and the notifies of a barrier with the policy
// Policy admit: each context for Spin, and a context that may park and use
// the futex for SpinThenPark.
template <class Ctx, class Policy>
concept CtxFitsBarrier = CtxFitsWaitPolicy<Ctx, Policy> && (!Policy::should_park || ::fixy::futex::CtxMayUseFutex<Ctx>);

namespace detail::barrier {

// The fan-in of the arrival tree, inside a group and over the groups.
inline constexpr std::uint32_t fan_in = 4;

// The words of one arrival line: fan_in for the children of the group, and
// fan_in for the children leaders.
inline constexpr std::uint32_t child_words = 2 * fan_in;

// No parent: the slot of the root.
inline constexpr std::uint32_t no_parent = 0xffffffffU;

// True when the word holds the episode or a later one.  A word only grows,
// so the difference modulo 2^32 is below 2^31 for a reached episode.
[[nodiscard]] constexpr bool has_reached(std::uint32_t word, std::uint32_t episode) noexcept {
    return word - episode < 0x80000000U;
}

// The arrival line of one slot: the word of each child (the arrival tree).
struct alignas(64) ArrivalLine {
    ::foundation::core::Atomic<std::uint32_t> words[child_words]{};
    // The bytes to the end of the line, named and const, so each part of the
    // line is Synchronized or const (foundation/Transfer.h).
    const unsigned char pad_after_words[64 - child_words * 4]{};
};

// The release word of a group or of the root, on a line of its own.
struct alignas(64) ReleaseLine {
    ::foundation::core::Atomic<std::uint32_t> episode{0};
    const unsigned char pad_after_episode[60]{};
};

// The counter of the central barrier, on a line of its own.
struct alignas(64) CountLine {
    ::foundation::core::Atomic<std::uint32_t> arrived{0};
    const unsigned char pad_after_arrived[60]{};
};

// The sum of the sizes of the groups: the count of the participants.  Each
// size is above zero, and the sizes sum to at most MaxParticipants.
template <std::size_t MaxParticipants>
[[nodiscard]] std::uint32_t participants_of(::foundation::core::View<std::uint32_t const> sizes) noexcept {
    CRUCIBLE_PRE(sizes.size() > 0 && sizes.size() <= MaxParticipants);
    std::uint32_t sum = 0;
    for (std::uint32_t const size : sizes) {
        CRUCIBLE_PRE(size > 0 && size <= MaxParticipants - sum);
        sum += size;
    }
    return sum;
}

// The place of one slot in the tree: its parent, its word in the line of its
// parent, the words of its children, its group, and whether it leads its
// group.
struct SlotPlan {
    std::uint32_t parent = no_parent;
    std::uint32_t word_in_parent = 0;
    std::uint32_t group = 0;
    std::uint32_t child_mask = 0;
    bool is_leader = false;
    unsigned char pad_after_leader[3]{};
};

// The shape of a barrier (the shape and the arrival tree): the plan of each
// slot and the count of the participants and of the groups.  The barrier
// holds it as a const member, so no thread writes it after the construction.
template <std::size_t MaxParticipants>
class Shape {
public:
    // The shape of groups of the sizes that sizes gives.  Each size is above
    // zero, and the sizes sum to at most MaxParticipants.  Complexity: linear
    // in the participants.
    explicit Shape(::foundation::core::View<std::uint32_t const> sizes) noexcept {
        CRUCIBLE_PRE(sizes.size() > 0 && sizes.size() <= MaxParticipants);
        std::uint32_t group_first[MaxParticipants]{};
        std::uint32_t first = 0;
        for (std::uint32_t const size : sizes) {
            CRUCIBLE_PRE(size > 0 && size <= MaxParticipants - first);
            group_first[groups_] = first;
            first += size;
            ++groups_;
        }
        participants_ = first;
        for (std::uint32_t g = 0; g < groups_; ++g) {
            std::uint32_t const end = g + 1 < groups_ ? group_first[g + 1] : participants_;
            plan_group_(g, group_first[g], end - group_first[g], group_first);
        }
    }

    // The plan of a slot below the count of the participants.
    [[nodiscard]] constexpr SlotPlan plan_of(std::uint32_t slot) const noexcept { return plan_[slot]; }
    [[nodiscard]] constexpr std::uint32_t participants() const noexcept { return participants_; }
    [[nodiscard]] constexpr std::uint32_t groups() const noexcept { return groups_; }

private:
    SlotPlan plan_[MaxParticipants]{};
    std::uint32_t participants_ = 0;
    std::uint32_t groups_ = 0;

    // The plan of the slots of group g (the arrival tree).
    void plan_group_(std::uint32_t g, std::uint32_t first, std::uint32_t size,
                     std::uint32_t const (&group_first)[MaxParticipants]) noexcept {
        for (std::uint32_t local = 0; local < size; ++local) {
            SlotPlan& slot = plan_[first + local];
            slot.group = g;
            slot.is_leader = local == 0;
            std::uint32_t mask = 0;
            for (std::uint32_t child = 0; child < fan_in; ++child) {
                if (local * fan_in + child + 1 < size) mask |= 1U << child;
            }
            if (local == 0) {
                for (std::uint32_t child = 0; child < fan_in; ++child) {
                    if (g * fan_in + child + 1 < groups_) mask |= 1U << (fan_in + child);
                }
                if (g != 0) {
                    slot.parent = group_first[(g - 1) / fan_in];
                    slot.word_in_parent = fan_in + (g - 1) % fan_in;
                }
            } else {
                slot.parent = first + (local - 1) / fan_in;
                slot.word_in_parent = (local - 1) % fan_in;
            }
            slot.child_mask = mask;
        }
    }
};

}  // namespace detail::barrier

// The seat of one participant of a barrier of the class Barrier (the seats): its
// slot, the count of its episodes and the binding of its barrier.  Only the barrier
// makes the binding key of the constructor, so a seat is a proof of its barrier
// (foundation/Transfer.h).  The class names its barrier as its argument, and the
// barrier names the brand of the scope.  So a closure can hold a seat, such as the
// body of a thread or the continuation of the calling thread.
template <class Barrier>
class [[nodiscard]][[= ::foundation::linear::linear{}]][[= ::foundation::linear::owes_consume{}]]
                   [[= ::foundation::linear::authority{}]][[= ::foundation::transfer::not_shareable{}]]
    BarrierSeat final {
    ::foundation::ChannelBinding<Barrier> barrier_;
    BarrierSlot slot_{std::uint32_t{0}};
    std::uint32_t episode_ = 0;

    // The key of the door through which only a seat arrives.
    using key_ = ::foundation::algebra::grade_key<BarrierSeat>;

public:
    [[nodiscard]] constexpr BarrierSeat(Barrier& barrier, ::foundation::BindingKey<Barrier> key,
                                        BarrierSlot slot) noexcept
        : barrier_{barrier, key}, slot_{slot} {}
    BarrierSeat(BarrierSeat const&) = delete("a seat is the one right of its slot to arrive");
    BarrierSeat& operator=(BarrierSeat const&) = delete("a seat is the one right of its slot to arrive");
    [[nodiscard]] constexpr BarrierSeat(BarrierSeat&&) noexcept = default;
    BarrierSeat& operator=(BarrierSeat&&) = delete("a seat binds one barrier for its life");
    ~BarrierSeat() = default;

    [[nodiscard]] constexpr BarrierSlot slot() const noexcept { return slot_; }

    // The episodes that this seat finished.
    [[nodiscard]] constexpr std::uint32_t episodes() const noexcept { return episode_; }

    // Arrives at the barrier and waits until each participant arrived in this
    // episode (the waits and order).  Complexity: that of pass_episode of the
    // barrier.
    template <class Ctx>
        requires CtxFitsBarrier<Ctx, typename Barrier::policy_type>
    void arrive_and_wait(Ctx const& ctx) & noexcept {
        ++episode_;
        barrier_->pass_episode(key_{}, ctx, slot_, episode_);
    }
    template <class Ctx>
    void arrive_and_wait(Ctx const& ctx) && = delete("this seat ends with the expression, so its slot arrives in one "
                                                     "episode and in no other.  Give the seat a name, or end it with "
                                                     "arrive_and_end in the last episode");

    // Arrives in the last episode of the group, waits until each participant
    // arrived in it, and ends the seat (the end of a seat).  The proof says so.
    // Complexity: that of arrive_and_wait.
    template <class Ctx>
        requires CtxFitsBarrier<Ctx, typename Barrier::policy_type>
    auto arrive_and_end(Ctx const& ctx) && noexcept -> ::foundation::EndProof<BarrierSeat> {
        barrier_->pass_episode(key_{}, ctx, slot_, episode_ + 1);
        barrier_.unbind();
        return {};
    }
};

namespace detail::barrier {

// The seat of each slot of a barrier below the count of its participants, in the
// order of the slots.  Complexity: linear in the participants.
template <class Barrier>
[[nodiscard]] typename Barrier::Rights seat_each_slot(Barrier& barrier, ::foundation::BindingKey<Barrier> key,
                                                      std::uint32_t participants) noexcept {
    typename Barrier::Rights seats{};
    for (std::uint32_t slot = 0; slot < participants; ++slot) {
        static_cast<void>(seats.append(BarrierSeat<Barrier>{barrier, key, BarrierSlot{slot}})
                              .expect("a barrier has at most MaxParticipants slots"));
    }
    return seats;
}

}  // namespace detail::barrier

template <class Policy, std::size_t MaxParticipants, ::foundation::brand::IsBrand Brand>
    requires WaitPolicy<Policy> && (MaxParticipants > 0) && (MaxParticipants <= 4096)
class[[= ::foundation::transfer::synchronized{}]] TreeBarrier
    : public ::foundation::Pinned<TreeBarrier<Policy, MaxParticipants, Brand>> {
public:
    using policy_type = Policy;
    using brand_type = Brand;
    static constexpr std::size_t max_participants = MaxParticipants;

    // The seat of one participant, and the seats of the slots of a barrier in the
    // order of the slots (the seats).
    using Seat = BarrierSeat<TreeBarrier>;
    using Rights = ::foundation::core::FixedList<Seat, MaxParticipants>;

    // The participants and the groups of the shape.
    [[nodiscard]] constexpr std::uint32_t participants() const noexcept { return shape_.participants(); }
    [[nodiscard]] constexpr std::uint32_t groups() const noexcept { return shape_.groups(); }

    // A barrier of groups of the sizes that group_sizes gives (the shape).
    // Only the scope of the barrier calls it.  Each size is above zero, and the
    // sizes sum to at most MaxParticipants.  Complexity: linear in the
    // participants.
    TreeBarrier(detail::slot_scope::ScopeKey const& /*key*/,
                ::foundation::core::View<std::uint32_t const> group_sizes) noexcept
        : shape_{group_sizes} {}

    // The seat of each slot.  The scope calls it one time for a barrier.
    // Complexity: linear in the participants.
    [[nodiscard]] Rights rights_of_each_slot(detail::slot_scope::ScopeKey const& /*key*/) noexcept {
        return detail::barrier::seat_each_slot(*this, ::foundation::BindingKey<TreeBarrier>{}, shape_.participants());
    }

    // The arrival and the wait of one seat in an episode (the arrival tree and the
    // release).  Only a seat calls it.  Complexity: the children of the slot, at
    // most 8 words, and the waits of the tree.
    template <class Ctx>
    void pass_episode(::foundation::algebra::grade_key<Seat> const& /*key*/, Ctx const& ctx, BarrierSlot seat_slot,
                      std::uint32_t episode) noexcept {
        std::uint32_t const slot = seat_slot.raw();
        detail::barrier::SlotPlan const plan = shape_.plan_of(slot);
        EventCount& own_events = group_events_[plan.group];
        if (plan.child_mask != 0) {
            std::uint32_t const mask = plan.child_mask;
            wait_for<Policy>(ctx, own_events, [this, slot, mask, episode]() noexcept {
                return have_children_arrived_(slot, mask, episode);
            });
        }
        if (plan.parent == detail::barrier::no_parent) {
            root_release_.episode.store_release(episode);
            notify_(ctx, leader_events_);
        } else {
            arrival_[plan.parent].words[plan.word_in_parent].store_release(episode);
            notify_(ctx, group_events_[shape_.plan_of(plan.parent).group]);
        }
        if (plan.is_leader) {
            wait_for<Policy>(ctx, leader_events_, [this, episode]() noexcept {
                return detail::barrier::has_reached(root_release_.episode.load_acquire(), episode);
            });
            group_release_[plan.group].episode.store_release(episode);
            notify_(ctx, own_events);
        } else {
            detail::barrier::ReleaseLine const& release = group_release_[plan.group];
            wait_for<Policy>(ctx, own_events, [&release, episode]() noexcept {
                return detail::barrier::has_reached(release.episode.load_acquire(), episode);
            });
        }
    }

private:
    // True when each child of the slot arrived in the episode.
    [[nodiscard]] bool have_children_arrived_(std::uint32_t slot, std::uint32_t mask,
                                              std::uint32_t episode) const noexcept {
        detail::barrier::ArrivalLine const& line = arrival_[slot];
        for (std::uint32_t word = 0; word < detail::barrier::child_words; ++word) {
            if ((mask & (1U << word)) == 0) continue;
            if (!detail::barrier::has_reached(line.words[word].load_acquire(), episode)) return false;
        }
        return true;
    }

    // Wakes each waiter of the event count, when a waiter can park.
    template <class Ctx>
    static void notify_(Ctx const& ctx, EventCount& events) noexcept {
        if constexpr (Policy::should_park) {
            events.notify_all(ctx);
        } else {
            static_cast<void>(ctx);
            static_cast<void>(events);
        }
    }

    // The lines that the threads write: the arrival line of each slot, the
    // release line of each group and of the root, and the event counts.  The
    // shape is const, so no thread writes it after the construction.  The byte
    // seal lets no image of bytes start a barrier, whose seats no mint gave
    // (foundation/ByteSeal.h).
    detail::barrier::ArrivalLine arrival_[MaxParticipants]{};
    detail::barrier::ReleaseLine group_release_[MaxParticipants]{};
    detail::barrier::ReleaseLine root_release_{};
    EventCount group_events_[MaxParticipants]{};
    EventCount leader_events_{};
    detail::barrier::Shape<MaxParticipants> const shape_;
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
};

template <class Policy, std::size_t MaxParticipants, ::foundation::brand::IsBrand Brand>
    requires WaitPolicy<Policy> && (MaxParticipants > 0) && (MaxParticipants <= 4096)
class[[= ::foundation::transfer::synchronized{}]] CentralBarrier
    : public ::foundation::Pinned<CentralBarrier<Policy, MaxParticipants, Brand>> {
public:
    using policy_type = Policy;
    using brand_type = Brand;
    static constexpr std::size_t max_participants = MaxParticipants;

    // The seat of one participant, and the seats of the slots of a barrier in the
    // order of the slots (the seats).
    using Seat = BarrierSeat<CentralBarrier>;
    using Rights = ::foundation::core::FixedList<Seat, MaxParticipants>;

    [[nodiscard]] constexpr std::uint32_t participants() const noexcept { return participants_; }

    // A barrier of the participants of groups of the sizes that group_sizes
    // gives, so a caller can change the form and keep the shape.  Only the
    // scope of the barrier calls it.  Each size is above zero, and the sizes
    // sum to at most MaxParticipants.  Complexity: linear in the groups.
    CentralBarrier(detail::slot_scope::ScopeKey const& /*key*/,
                   ::foundation::core::View<std::uint32_t const> group_sizes) noexcept
        : participants_{detail::barrier::participants_of<MaxParticipants>(group_sizes)} {}

    // The seat of each slot, as rights_of_each_slot of TreeBarrier.
    [[nodiscard]] Rights rights_of_each_slot(detail::slot_scope::ScopeKey const& /*key*/) noexcept {
        return detail::barrier::seat_each_slot(*this, ::foundation::BindingKey<CentralBarrier>{}, participants_);
    }

    // The arrival and the wait of one seat in an episode (the central counter).
    // Only a seat calls it.  Complexity: one fetch_add, and the wait.
    template <class Ctx>
    void pass_episode(::foundation::algebra::grade_key<Seat> const& /*key*/, Ctx const& ctx, BarrierSlot /*seat_slot*/,
                      std::uint32_t episode) noexcept {
        std::uint32_t const arrived = count_.arrived.fetch_add_acq_rel(1) + 1;
        CRUCIBLE_FATAL_INVARIANT(arrived <= participants_);
        if (arrived == participants_) {
            count_.arrived.store_release(0);
            release_.episode.store_release(episode);
            if constexpr (Policy::should_park) events_.notify_all(ctx);
            return;
        }
        wait_for<Policy>(ctx, events_, [this, episode]() noexcept {
            return detail::barrier::has_reached(release_.episode.load_acquire(), episode);
        });
    }

private:
    // The counter and the release word, each on a line of its own, and the
    // event count.  The count of the participants is const, so no thread writes
    // it after the construction.  The byte seal is that of TreeBarrier.
    detail::barrier::CountLine count_{};
    detail::barrier::ReleaseLine release_{};
    EventCount events_{};
    std::uint32_t const participants_;
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
};

// Builds a tree barrier of groups of the sizes that group_sizes gives, calls
// body(barrier, seats) one time, and gives the value of the body, or Unit (the
// seats).  Each size is above zero, and the sizes sum to at most
// MaxParticipants.  The pack Refused takes each explicit template argument
// after the two named ones and refuses it, so no caller names the brand of the
// scope.  Complexity: linear in the participants.
template <class Policy, std::size_t MaxParticipants, class... Refused, class Body,
          ::foundation::brand::IsBrand Fresh = CRUCIBLE_SCOPE_BRAND>
    requires ::foundation::core::NamesNoArgument<Refused...>
          && detail::slot_scope::BodyLeavesScope<Body, TreeBarrier<Policy, MaxParticipants, Fresh>>
[[nodiscard]] CRUCIBLE_INLINE detail::slot_scope::scope_value_t<Body, TreeBarrier<Policy, MaxParticipants, Fresh>>
mint_tree_barrier(::foundation::core::View<std::uint32_t const> group_sizes, Body&& body) noexcept {
    return detail::slot_scope::ScopeDoor::run<TreeBarrier<Policy, MaxParticipants, Fresh>>(group_sizes,
                                                                                           static_cast<Body&&>(body));
}

// A body that does not fit the scope binds to this overload, so the refusal gives
// the reasons.
template <class Policy, std::size_t MaxParticipants, class... Refused, class Body,
          ::foundation::brand::IsBrand Fresh = CRUCIBLE_SCOPE_BRAND>
    requires ::foundation::core::NamesNoArgument<Refused...>
              && (!detail::slot_scope::BodyLeavesScope<Body, TreeBarrier<Policy, MaxParticipants, Fresh>>)
void mint_tree_barrier(::foundation::core::View<std::uint32_t const> group_sizes,
                       Body&& body) = delete("mint_tree_barrier: " CRUCIBLE_SLOT_SCOPE_BODY_REFUSAL);

// The mint of a central barrier, as mint_tree_barrier.
template <class Policy, std::size_t MaxParticipants, class... Refused, class Body,
          ::foundation::brand::IsBrand Fresh = CRUCIBLE_SCOPE_BRAND>
    requires ::foundation::core::NamesNoArgument<Refused...>
          && detail::slot_scope::BodyLeavesScope<Body, CentralBarrier<Policy, MaxParticipants, Fresh>>
[[nodiscard]] CRUCIBLE_INLINE detail::slot_scope::scope_value_t<Body, CentralBarrier<Policy, MaxParticipants, Fresh>>
mint_central_barrier(::foundation::core::View<std::uint32_t const> group_sizes, Body&& body) noexcept {
    return detail::slot_scope::ScopeDoor::run<CentralBarrier<Policy, MaxParticipants, Fresh>>(
        group_sizes, static_cast<Body&&>(body));
}

template <class Policy, std::size_t MaxParticipants, class... Refused, class Body,
          ::foundation::brand::IsBrand Fresh = CRUCIBLE_SCOPE_BRAND>
    requires ::foundation::core::NamesNoArgument<Refused...>
              && (!detail::slot_scope::BodyLeavesScope<Body, CentralBarrier<Policy, MaxParticipants, Fresh>>)
void mint_central_barrier(::foundation::core::View<std::uint32_t const> group_sizes,
                          Body&& body) = delete("mint_central_barrier: " CRUCIBLE_SLOT_SCOPE_BODY_REFUSAL);

}  // namespace fixy::concurrent
