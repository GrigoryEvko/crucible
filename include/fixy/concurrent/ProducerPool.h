#pragma once

// The pool of a merge channel: the right to let producers join while the channel lives.
//
//   using Shape = Late<MergeOf<T, LaneCells{1024}, LaneCount{14}>>;
//   mint_merge<Shape>(alloc, Shape::producer_count::constant<2, 14>(),
//                     [&](auto& channel, auto consumer, auto producers, auto pool) noexcept {
//       pool.open(nondet).match(on_producer, on_no_lane);   // one more producer
//       auto second = pool.split();                         // a pool for one more thread
//       std::move(pool).withdraw().match(on_rest, on_pool); // no producer lives, or the pool back
//       rest.receive(consumer, nondet).match(on_item, on_drained); // in on_rest: an item, or none is left
//       std::move(second).close();                          // nobody joins through it any more
//   });
//
// Owner
//   The mint gives the body one pool.  It is a linear end of the channel, as a producer is, and it
//   has no lane.  One thread owns it at a time, and it goes to a different thread by move.  A
//   producer that joins starts in the hand of the owner of the pool, which gives it to a thread.
//   split() makes a second pool, so that two threads can let producers join at the same time.
//
// Count of the ends
//   One count of the channel holds each live producer and each live pool.  Only the owner of a
//   live pool adds to it, and that pool is in the count at that time.  So the count never leaves
//   zero, and no producer joins after the end of the stream.
//   The consumer gets the end of the stream only after each pool closed too.  A pool that nobody
//   uses thus keeps the stream open.  So a pool owes its close(), as a producer does.  Three things
//   refuse a loss when the program compiles:
//     - A worker of run_beside_rights that gives back no proof of its pool does not compile
//       (fixy/os/ThreadTasks.h).
//     - A split() whose pool the code discards does not compile, because the class is [[nodiscard]],
//       and the mint refuses a body that can only look at its pool.
//     - The rule must-consume of the quarantine plugin finds a local pool that a path drops, and a
//       pool that a cast to void discards.  Only this rule finds a pool that the caller of
//       run_beside_rights keeps for the work beside the workers, and then forgets.
//   No rule sees a pool that is lost in a holder (the ends of fixy/concurrent/MergeChannel.h).  The
//   consumer would then wait for ever, and the body of the mint would not return.  So the destructor
//   of a pool that did not close ends the process.
//
// Lanes
//   The caller gives the mint the count of the first producers and the count of the lanes.  The
//   lanes bound the producers that live at one time, and not those that ever join.  The close of a
//   producer gives its lane back, and open() takes the first free lane.  It gives no value while
//   each lane has a producer.
//   The set of the free lanes stands on a line of its own.  No push and no receive reads it.
//   One word of the set holds 64 lanes, and open() reads word after word.  So with more than 64
//   lanes, open() can give no value although some lane was free at each moment of the call.
//   open() does not ask whether the consumer closed.  A send of such a producer tells it.
//   A receive that finds nothing reads each lane of the mint, also one with no producer.  So more
//   lanes than live producers cost the consumer time, and each lane costs its memory from the start.
//
// Limit of a wait
//   No wait can try open() as its condition.  No step of the channel notifies a count when a lane gets
//   free, so a pool takes no brand of its own, and no wait can borrow one (the brand of the ends of
//   fixy/concurrent/MergeChannel.h).  A caller with no free lane waits for a fact of its own, such as
//   a count of the producers that closed, and then opens again.
//
// Order of the items
//   Which lane a producer gets reads the schedule, so open() takes the tag of Nondet.  A caller can
//   rely on these facts:
//     - The items of one producer come in the order of its pushes.
//     - The items of a producer that closed come before each item of a producer that takes its lane.
//     - When a producer closed before a second one joined, no order follows from that alone.  The
//       second one can have a different lane, and the walk of the consumer can read that one first.
//   Nothing else follows from the lanes.  The same inputs can put an item into a different lane in
//   the next run.
//
// Withdrawal
//   std::move(pool).withdraw() tells whether each producer and each other pool closed.  If so, it
//   gives a ProducersAtRest, which holds the pool.  Else it gives the pool back, and nothing changed.
//   One read of the count with acquire order proves it: the pool of the caller is in the count, it
//   is the only one there, and only a live pool adds.  So no producer comes after the read, and the
//   read sees the last step of each close.
//   While the ProducersAtRest lives, nobody pushes, and the stream stays open.  Each push came
//   before the read.  So its receive() gives each item that is left, and then Drained, which is
//   final until give_back() gives the pool again.  receive() takes the consumer, so the thread that
//   holds the proof must own the consumer too.
//   An empty ring from before the proof counts for nothing.  A producer can push and close after that
//   receive and before the withdrawal, and its item is then still in its lane.  So a program
//   withdraws first and drains after that.
//
// Generations
//   The type of a pool counts the splits between the pool of the mint and it.  A producer that a
//   pool opens is one generation later than the pool.  So the holder of one end makes only ends of
//   other types from it, and no proof of a later end is a proof of the one that the thread holds
//   (foundation/EndProof.h).  For a thread with two ends, the rules must-consume and use-after-move
//   of the quarantine plugin see the lost one.
//   The code writes each generation, so the depth is fixed when the program compiles.

#include <fixy/concurrent/ChannelEnd.h>
#include <fixy/os/Futex.h>

#include <foundation/Brand.h>
#include <foundation/ChannelBinding.h>
#include <foundation/EndProof.h>
#include <foundation/Linear.h>
#include <foundation/Platform.h>
#include <foundation/Transfer.h>
#include <foundation/algebra/Graded.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Fatal.h>
#include <foundation/core/Index.h>
#include <foundation/core/OneOf.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <cstdint>
#include <utility>

// The claims of the carriers of this header that no lattice grades
// (foundation/diag/RowHash.h).
namespace fixy::row_discipline {
struct producer_pool;
struct producers_at_rest;
}  // namespace fixy::row_discipline

namespace fixy::concurrent {

// The generation of a producer or of a pool: the mint gives the first one, and each split and each
// open adds one (the generations).
enum class Generation : std::uint32_t {
    first = 0,
};

[[nodiscard]] consteval Generation next_generation(Generation parent) noexcept {
    return static_cast<Generation>(static_cast<std::uint32_t>(parent) + 1);
}

// The answer of a receive at rest after the last item: no lane holds one, and none comes before the
// pool is back (the withdrawal).
struct Drained final {};

// The pool of a caller while no producer and no other pool lives (the withdrawal).  Only the pool
// makes one, and give_back() is the one way out.
template <class Pool>
class [[nodiscard]][[= ::foundation::linear::linear{}]][[= ::foundation::linear::owes_consume{}]]
                   [[= ::foundation::linear::authority{}]][[= ::foundation::transfer::not_shareable{}]]
    ProducersAtRest final {
    Pool pool_;

    [[nodiscard]] explicit ProducersAtRest(Pool&& pool) noexcept : pool_{std::move(pool)} {}
    friend Pool;

public:
    using brand_type = typename Pool::brand_type;
    using row_discipline = ::fixy::row_discipline::producers_at_rest;
    using row_payload = Pool;

    ProducersAtRest(ProducersAtRest const&) = delete("it holds the one pool of its caller");
    ProducersAtRest& operator=(ProducersAtRest const&) = delete("it holds the one pool of its caller");
    [[nodiscard]] ProducersAtRest(ProducersAtRest&&) noexcept = default;
    ProducersAtRest& operator=(ProducersAtRest&&) = delete("it holds one pool for its life");
    ~ProducersAtRest() = default;

    // An item that is left, or Drained.  The type of the consumer names the brand of the channel, so
    // it is the consumer of this channel.  given is what its try_receive takes: the tag of Nondet, or
    // the context in the parked shape.  Complexity: that of the receive.
    template <class Given>
        requires requires(typename Pool::channel_type::ConsumerEnd& consumer, Given const& given) {
            consumer.try_receive(given);
        }
    [[nodiscard]] auto receive(typename Pool::channel_type::ConsumerEnd& consumer, Given const& given) & noexcept {
        using Item = typename Pool::channel_type::value_type;
        using Answer = ::foundation::core::OneOf<Item, Drained>;
        auto const on_end = [](StreamEnded) noexcept -> Answer {
            ::foundation::core::fatal("the pool of this proof lives, so the stream has no end yet");
        };
        return consumer.try_receive(given).match([](Item item) noexcept { return Answer{std::move(item)}; },
                                                 [](RingEmpty) noexcept { return Answer{Drained{}}; }, on_end);
    }

    // The pool again, so producers can join.
    [[nodiscard]] Pool give_back() && noexcept { return std::move(pool_); }
};

// What a pool holds of an inner pool when its channel holds no channel.
struct NoInnerPool final {};

// A pool of the merge channel of the class Channel (the owner).  Only the channel makes the binding
// key of the constructor.  A channel that holds a channel, as the parked one does, gives its pool the
// pool of the inner channel, as its producers hold the inner producers.
template <class Channel, Generation How>
class [[nodiscard]][[= ::foundation::linear::linear{}]][[= ::foundation::linear::owes_consume{}]]
                   [[= ::foundation::linear::authority{}]][[= ::foundation::transfer::not_shareable{}]]
    ProducerPool final {
    using inner_pool = typename Channel::template inner_pool<How>;

    ::foundation::ChannelBinding<Channel> channel_;
    [[no_unique_address]] inner_pool inner_;

    // The key of the doors of the channel that only a pool calls.
    using key_ = ::foundation::algebra::grade_key<ProducerPool>;

public:
    using channel_type = Channel;
    using brand_type = typename Channel::brand_type;
    using row_discipline = ::fixy::row_discipline::producer_pool;
    using row_payload = typename Channel::value_type;

    // The pool that a split gives, the producer that an open gives, and the proof of a withdrawal.
    using Child = ProducerPool<Channel, next_generation(How)>;
    using Producer = typename Channel::template producer_of<next_generation(How)>;
    using AtRest = ProducersAtRest<ProducerPool>;

    [[nodiscard]] constexpr ProducerPool(Channel& channel, ::foundation::BindingKey<Channel> key,
                                         inner_pool inner) noexcept
        : channel_{channel, key}, inner_{std::move(inner)} {}
    ProducerPool(ProducerPool const&) = delete("a pool is one right to let producers join.  Call split");
    ProducerPool& operator=(ProducerPool const&) = delete("a pool is one right to let producers join.  Call split");
    [[nodiscard]] constexpr ProducerPool(ProducerPool&&) noexcept = default;
    ProducerPool& operator=(ProducerPool&&) = delete("a pool binds one channel for its life");
    // A pool that is lost ends the process here (the count of the ends).
    constexpr ~ProducerPool() {
        if (channel_.is_bound()) [[unlikely]] {
            ::foundation::core::fatal("a pool of a merge channel ended with no close, and its consumer would wait for "
                                      "ever");
        }
    }

    // A second pool of the channel.  Complexity: one read-modify-write.
    [[nodiscard]] Child split() & noexcept { return channel_->split_pool(key_{}, inner_); }
    Child split() && = delete("this pool ends with the expression, and the channel still counts it.  Give the pool a "
                              "name, and end it with close");

    // A producer in the first free lane, or no value while each lane has a producer (the lanes).
    // Complexity: linear in the bound of the lanes divided by 64, and two read-modify-writes.
    [[nodiscard]] ::foundation::core::Option<Producer> open(::foundation::effects::cap::Nondet nondet) & noexcept {
        return channel_->open_late(key_{}, inner_, nondet);
    }
    void open(::foundation::effects::cap::Nondet nondet) && = delete(
        "this pool ends with the expression, and the channel still counts it.  Give the pool a name, and end it with "
        "close");

    // The count of the producers that hold a lane, with the first ones and with no pool.  A snapshot
    // for a person or a program that watches the channel: a producer can open or close before the
    // caller reads the answer.  So a count of zero is no proof that nobody pushes, and only a
    // withdrawal is one.  With more than 64 lanes, the count is the state of no single moment.
    // Complexity: linear in the bound of the lanes.
    [[nodiscard]] std::size_t count_live_producers(::foundation::effects::cap::Nondet nondet) const noexcept {
        return channel_->count_live_producers(key_{}, inner_, nondet);
    }

    // A OneOf of the proof that no producer and no other pool lives, and of the pool back (the
    // withdrawal).  The result is deduced, because a OneOf asks its alternatives to be complete.
    // Complexity: one acquire load.
    [[nodiscard]] auto withdraw() && noexcept {
        using Withdrawn = ::foundation::core::OneOf<AtRest, ProducerPool>;
        if (channel_->is_only_end(key_{})) return Withdrawn{AtRest{std::move(*this)}};
        return Withdrawn{std::move(*this)};
    }

    // Ends this pool.  The proof says so.  The pool of a parked channel can be the last end that
    // closes, and it then wakes the consumer, so its close takes the context of its thread.
    // Complexity: one read-modify-write, and two in a parked channel.
    auto close() && noexcept -> ::foundation::EndProof<ProducerPool>
        requires(!Channel::wakes_its_waiters)
    {
        channel_->end_pool(key_{}, std::move(inner_));
        channel_.unbind();
        return {};
    }
    template <class Ctx>
        requires(Channel::wakes_its_waiters) && ::fixy::futex::CtxMayUseFutex<Ctx>
    auto close(Ctx const& ctx) && noexcept -> ::foundation::EndProof<ProducerPool> {
        channel_->end_pool(key_{}, std::move(inner_), ctx);
        channel_.unbind();
        return {};
    }

    [[nodiscard]] constexpr ::foundation::ChannelIdentity<Channel> channel_identity() const noexcept {
        return channel_.identity();
    }
};

// The count of the first producers of a merge channel with a pool, and the count of its lanes: from
// 1 to Most lanes, and at most as many first producers (the lanes).  Most is a LaneCount.
template <auto Most>
class JoinCount final {
    static constexpr std::int64_t most_ = static_cast<std::int64_t>(Most);

public:
    using first_count = ::foundation::core::Ranged<0, most_>;
    using lane_count = ::foundation::core::Ranged<1, most_>;

private:
    first_count first_;
    lane_count lanes_;

    [[nodiscard]] constexpr JoinCount(first_count first, lane_count lanes) noexcept : first_{first}, lanes_{lanes} {}

public:
    // An Option of the two counts, with no value when they break a bound.  The result is deduced,
    // because an Option asks its payload to be complete.
    [[nodiscard]] static constexpr auto check(std::uint32_t first, std::uint32_t lanes) noexcept {
        using Result = ::foundation::core::Option<JoinCount>;
        auto first_checked = first_count::check(first);
        auto lanes_checked = lane_count::check(lanes);
        if (first_checked.is_none() || lanes_checked.is_none() || first > lanes) {
            return Result{::foundation::core::none};
        }
        return Result::some(
            JoinCount{std::move(first_checked).expect("the test above found the count of the producers"),
                      std::move(lanes_checked).expect("the test above found the count of the lanes")});
    }
    template <std::int64_t First, std::int64_t Lanes>
        requires(0 <= First && First <= Lanes && 1 <= Lanes && Lanes <= most_)
    [[nodiscard]] static constexpr JoinCount constant() noexcept {
        return JoinCount{first_count::template constant<First>(), lane_count::template constant<Lanes>()};
    }

    [[nodiscard]] constexpr first_count first() const noexcept { return first_; }
    [[nodiscard]] constexpr lane_count lanes() const noexcept { return lanes_; }
};

// A shape that states the parts of a channel with a pool: MergeOf and ParkedMergeOf.
template <class Shape>
concept ShapeWithPool = requires {
    typename Shape::item_type;
    typename Shape::late_producer_count;
    typename Shape::late_lanes_of_mint;
};

// The shape of a merge channel whose mint also gives a pool.  The mint takes the count of the first
// producers and the count of the lanes.
template <ShapeWithPool Shape>
struct Late final {
    using item_type = typename Shape::item_type;
    using producer_count = typename Shape::late_producer_count;
    using lanes_of_mint = typename Shape::late_lanes_of_mint;
    template <::foundation::brand::IsBrand Brand>
    using channel = typename Shape::template late_channel<Brand>;
};

}  // namespace fixy::concurrent
