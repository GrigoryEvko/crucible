#pragma once

// A merge channel that owns the event counts of its waits (the parked shape).
//
//   using Shape = ParkedMergeOf<T, LaneCells{1024}, LaneCount{14}>;
//   mint_merge<Shape>(alloc, count, [&](auto& channel, auto consumer, auto producers) noexcept {
//       ... each thread owns one producer, and one thread owns the consumer ...
//   });
//   producer.send_waiting(ctx, item).match(on_taken, on_gone);
//   std::move(producer).close(ctx);
//   consumer.receive_waiting(ctx).match(on_item, on_end);
//
//   Each wait takes a policy, such as receive_waiting<SpinFor<500_us>>(ctx), or the default
//   spin (the policy of fixy/concurrent/EventCount.h).
//
// Counts of the waits
//   A wait that parks ends only when the other side notifies the same count after it changed the
//   condition of the wait.  This channel holds the counts, and no door of an end takes one.  So
//   no caller pairs a wait with a wrong count, and none forgets a notify:
//     - The consumer parks on items.  A push notifies items, and the close of the last producer
//       notifies items after the end of the stream.
//     - A producer parks on the room of its lane.  The consumer notifies the room of a lane at
//       each publish of the tail of that lane, and its close notifies the room of each lane.
//   Each door that notifies takes the context of its caller, because a notify that finds a waiter
//   makes a system call, and the context of the hot path owns no Block.
//
// Shape
//   The channel holds a MergeChannel, and each of its ends holds the end of that channel.  So the
//   lanes, the end of the stream, the end of the consumer and the way of a Box are those of
//   fixy/concurrent/MergeChannel.h.  mint_merge builds both shapes.
//
// Room of a lane
//   The consumer publishes the tail of a lane at each tail_interval pops, and when it leaves the
//   lane (the room of fixy/concurrent/MergeRing.h).  A receive that finds no item left each lane,
//   so each producer has its free cells before the consumer parks.
//
// Last touch
//   A close stores the end of its side first and notifies after that.  The other side can see the
//   end between the two and return.  So each close counts its end out after its notify, and that
//   step is its last touch of the channel.  The mint reads that count after the body, and an end
//   that did not close ends the process.  A body that gives an end to a thread that it does not
//   join waits until has_each_side_ended is true.
//
// Pool
//   The shape Late<ParkedMergeOf<...>> also gives a pool (fixy/concurrent/ProducerPool.h).  A pool
//   stands in the count of the stream and in the count of the last touches, as a producer does.  Its
//   close can be the last one of the stream, so it takes a context and wakes the consumer.
//   A withdrawal reads the count of the last touches.  The consumer stands there with the top bit,
//   and the producers and the pools with the low bits.  So a consumer that closed never looks like a
//   producer that did.  In a shape with no pool, each end counts as one.
//
// Cost
//   A push and a published tail pay one seq_cst fence and one load of the count that they notify.
//   A notify that finds a waiter makes one system call.  A close pays one read-modify-write more
//   than that of the plain channel.

#include <fixy/concurrent/ChannelEnd.h>
#include <fixy/concurrent/EventCount.h>
#include <fixy/concurrent/LaneRing.h>
#include <fixy/concurrent/MergeChannel.h>
#include <fixy/concurrent/SlotScope.h>
#include <fixy/concurrent/WorkingSet.h>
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
#include <foundation/alloc/PlaceFacts.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Index.h>
#include <foundation/core/List.h>
#include <foundation/core/OneOf.h>
#include <foundation/core/Record.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <utility>

// The claims of the carriers of this header that no lattice grades
// (foundation/diag/RowHash.h).
namespace fixy::row_discipline {
struct parked_merge_channel;
struct parked_merge_producer;
struct parked_merge_consumer;
}  // namespace fixy::row_discipline

namespace fixy::concurrent {

// A context of the consumer: a receive reads the schedule, and its notify can make a system call.
template <class Ctx>
concept CtxReceivesParked = ::fixy::futex::CtxMayUseFutex<Ctx>
                         && ::foundation::effects::CtxOwnsAllOf<Ctx, ::foundation::effects::Effect::Nondet>;

namespace detail::parked_merge {

// The answers of the sends of an item: a value stays with the caller, and a Box comes back.
template <class Item>
struct Answers final {
    using gone = ConsumerGone;
    using full = LaneFull;
};
template <ChannelBox Item>
struct Answers<Item> final {
    using gone = GivenBack<ConsumerGone, Item>;
    using full = GivenBack<LaneFull, Item>;
};

}  // namespace detail::parked_merge

// One producer of a parked merge channel of the class Channel (the counts of the waits).  How is the
// generation of a producer that a pool opened (the generations of fixy/concurrent/ProducerPool.h).
template <class Channel, Generation How, ::foundation::brand::IsBrand Scope>
class [[nodiscard]][[= ::foundation::linear::linear{}]][[= ::foundation::linear::owes_consume{}]]
                   [[= ::foundation::linear::authority{}]][[= ::foundation::transfer::not_shareable{}]]
    ParkedMergeProducer final {
    using item_type = typename Channel::value_type;
    using inner_end = typename Channel::inner_channel::template producer_of<How>;
    using gone_ = typename detail::parked_merge::Answers<item_type>::gone;
    using full_ = typename detail::parked_merge::Answers<item_type>::full;

    // The end of the inner channel.  A producer that is lost ends the process in its destructor.
    inner_end inner_;
    // The channel, until a move or close() empties the binding.  It holds the counts of the waits.
    ::foundation::ChannelBinding<Channel> channel_;
    // The same channel for the notify after a push.  A push of a spent producer ends the process in
    // inner_, so no notify comes after it, and the notify pays no test of the binding.
    ::foundation::core::Ref<Channel, ::foundation::core::stated_brand_t<typename Channel::brand_type>> const waits_;
    // The place of the count on which the producer waits for room.
    typename Channel::room_index room_;

    // The key of the door through which only a producer ends.
    using key_ = ::foundation::algebra::grade_key<ParkedMergeProducer>;

public:
    // A stage reads the item of a producer that takes a context from this name.
    using value_type = item_type;
    using channel_type = Channel;
    using brand_type = typename Channel::brand_type;
    using row_discipline = ::fixy::row_discipline::parked_merge_producer;
    using row_payload = item_type;
    static constexpr ChannelForm channel_form = ChannelForm::merge;
    static constexpr std::size_t channel_capacity = Channel::channel_capacity;
    // A push touches the lines of the inner push and the line of items.
    static constexpr std::size_t per_call_working_set =
        saturating_ws_add(inner_end::per_call_working_set, sizeof(EventCount));

    // What a send with no deadline gives: the lane holds the item, or the consumer is gone.
    using Waited = ::foundation::core::OneOf<ItemTaken, gone_>;
    // What a send with no wait gives, and one with a deadline, where LaneFull is the deadline.
    using Tried = ::foundation::core::OneOf<ItemTaken, full_, gone_>;

    [[nodiscard]] ParkedMergeProducer(Channel& channel, ::foundation::BindingKey<Channel> key, inner_end&& inner,
                                      typename Channel::room_index room) noexcept
        : inner_{std::move(inner)}, channel_{channel, key}, waits_{::foundation::core::to(channel)}, room_{room} {}
    ParkedMergeProducer(ParkedMergeProducer const&) = delete("a producer is the one right to push into its lane");
    ParkedMergeProducer&
    operator=(ParkedMergeProducer const&) = delete("a producer is the one right to push into its lane");
    [[nodiscard]] ParkedMergeProducer(ParkedMergeProducer&&) noexcept = default;
    ParkedMergeProducer& operator=(ParkedMergeProducer&&) = delete("a producer binds one channel for its life");
    ~ParkedMergeProducer() = default;

    // Pushes the item and notifies items, or gives false when the lane is full.
    template <class Ctx>
        requires ::fixy::futex::CtxMayUseFutex<Ctx> && ChannelValue<item_type>
    [[nodiscard]] CRUCIBLE_HOT bool try_push(Ctx const& ctx, item_type const& item) noexcept {
        if (!inner_.try_push(item)) [[unlikely]]
            return false;
        waits_->notify_items(key_{}, ctx);
        return true;
    }

    // Gives the Box to the lane and notifies items.  A full lane gives the same Box back.
    template <class Ctx>
        requires ::fixy::futex::CtxMayUseFutex<Ctx> && ChannelBox<item_type>
    [[nodiscard]] CRUCIBLE_HOT ::foundation::core::Option<item_type> try_push(Ctx const& ctx,
                                                                              item_type&& box) noexcept {
        ::foundation::core::Option<item_type> refused = inner_.try_push(std::move(box));
        if (refused.is_none()) [[likely]]
            waits_->notify_items(key_{}, ctx);
        return refused;
    }

    // As try_push, and it tells a full lane from a consumer that is gone (the end of the consumer
    // of fixy/concurrent/MergeChannel.h).
    template <class Ctx>
        requires ::fixy::futex::CtxMayUseFutex<Ctx> && ChannelValue<item_type>
    [[nodiscard]] CRUCIBLE_HOT Tried try_send(Ctx const& ctx, item_type const& item) & noexcept {
        Tried answer = inner_.try_send(item);
        if (answer.template is<ItemTaken>()) [[likely]]
            waits_->notify_items(key_{}, ctx);
        return answer;
    }
    template <class Ctx>
        requires ::fixy::futex::CtxMayUseFutex<Ctx> && ChannelBox<item_type>
    [[nodiscard]] CRUCIBLE_HOT Tried try_send(Ctx const& ctx, item_type&& box) & noexcept {
        Tried answer = inner_.try_send(std::move(box));
        if (answer.template is<ItemTaken>()) [[likely]]
            waits_->notify_items(key_{}, ctx);
        return answer;
    }

    // Sends the item, and waits by Policy on the room of the lane while the lane is full.  The
    // call ends when the lane took the item or when the consumer closed.
    template <WaitPolicy Policy = DefaultSpin, class Ctx>
        requires CtxFitsWaitPolicy<Ctx, Policy> && ::fixy::futex::CtxMayUseFutex<Ctx> && ChannelValue<item_type>
    [[nodiscard]] Waited send_waiting(Ctx const& ctx, item_type const& item) & noexcept {
        if (try_push(ctx, item)) [[likely]]
            return Waited{ItemTaken{}};
        return without_full_(send_after_wait_<Policy>(ctx, item));
    }
    template <WaitPolicy Policy = DefaultSpin, class Ctx>
        requires CtxFitsWaitPolicy<Ctx, Policy> && ::fixy::futex::CtxMayUseFutex<Ctx> && ChannelBox<item_type>
    [[nodiscard]] Waited send_waiting(Ctx const& ctx, item_type&& box) & noexcept {
        ::foundation::core::Option<item_type> refused = try_push(ctx, std::move(box));
        if (refused.is_none()) [[likely]]
            return Waited{ItemTaken{}};
        return without_full_(send_after_wait_<Policy>(ctx, std::move(refused)));
    }

    // As send_waiting, and the wait ends at deadline with LaneFull.
    template <WaitPolicy Policy = DefaultSpin, class Ctx>
        requires CtxFitsWaitPolicy<Ctx, Policy> && ::fixy::futex::CtxMayUseFutex<Ctx> && ChannelValue<item_type>
    [[nodiscard]] Tried send_waiting_until(Ctx const& ctx, item_type const& item,
                                           ::fixy::futex::Deadline const& deadline) & noexcept {
        if (try_push(ctx, item)) [[likely]]
            return Tried{ItemTaken{}};
        return send_after_wait_<Policy>(ctx, item, deadline);
    }
    template <WaitPolicy Policy = DefaultSpin, class Ctx>
        requires CtxFitsWaitPolicy<Ctx, Policy> && ::fixy::futex::CtxMayUseFutex<Ctx> && ChannelBox<item_type>
    [[nodiscard]] Tried send_waiting_until(Ctx const& ctx, item_type&& box,
                                           ::fixy::futex::Deadline const& deadline) & noexcept {
        ::foundation::core::Option<item_type> refused = try_push(ctx, std::move(box));
        if (refused.is_none()) [[likely]]
            return Tried{ItemTaken{}};
        return send_after_wait_<Policy>(ctx, std::move(refused), deadline);
    }

    // Ends this producer of the stream, and the last one notifies items (the last touch).  The
    // proof says so.  Complexity: two read-modify-writes.
    template <class Ctx>
        requires ::fixy::futex::CtxMayUseFutex<Ctx>
    auto close(Ctx const& ctx) && noexcept -> ::foundation::EndProof<ParkedMergeProducer> {
        static_cast<void>(std::move(inner_).close());
        channel_->end_producer(key_{}, ctx);
        channel_.unbind();
        return {};
    }

    [[nodiscard]] constexpr ::foundation::ChannelIdentity<Channel> channel_identity() const noexcept {
        return channel_.identity();
    }

private:
    // The answer of a wait with no deadline, which never ends with a full lane.
    [[nodiscard]] static Waited without_full_(Tried&& answer) noexcept {
        return std::move(answer).match(
            [](ItemTaken taken) noexcept { return Waited{taken}; },
            [](full_ /*full*/) noexcept -> Waited {
                ::foundation::core::fatal("a wait with no deadline ends with an item in the lane or with no consumer");
            },
            [](gone_ gone) noexcept { return Waited{std::move(gone)}; });
    }

    // The wait of a send after a first push into a full lane.  The condition of the wait is a send.
    // The call is out of line, so a push that the lane takes at once holds no code of the wait.
    template <WaitPolicy Policy, class Ctx, class... Bound>
        requires ChannelValue<item_type>
    [[nodiscard]] CRUCIBLE_COLD Tried send_after_wait_(Ctx const& ctx, item_type const& item,
                                                       Bound const&... bound) noexcept {
        bool is_taken = false;
        auto condition = [this, &item, &is_taken]() noexcept {
            return inner_.try_send(item).match(
                [&is_taken](ItemTaken) noexcept {
                    is_taken = true;
                    return true;
                },
                [](LaneFull) noexcept { return false; }, [](ConsumerGone) noexcept { return true; });
        };
        bool const has_passed = channel_->template wait_for_room<Policy>(key_{}, ctx, room_, condition, bound...);
        if (is_taken) {
            waits_->notify_items(key_{}, ctx);
            return Tried{ItemTaken{}};
        }
        return has_passed ? Tried{LaneFull{}} : Tried{ConsumerGone{}};
    }

    // The same for a Box, which pending holds between two sends.
    template <WaitPolicy Policy, class Ctx, class... Bound>
        requires ChannelBox<item_type>
    [[nodiscard]] CRUCIBLE_COLD Tried send_after_wait_(Ctx const& ctx, ::foundation::core::Option<item_type> pending,
                                                       Bound const&... bound) noexcept {
        auto condition = [this, &pending]() noexcept {
            CRUCIBLE_LET_ELSE(box, pending.take(), true);
            return inner_.try_send(std::move(box))
                .match([](ItemTaken) noexcept { return true; },
                       [&pending](full_ full) noexcept {
                           pending.fill(std::move(full).take_item());
                           return false;
                       },
                       [&pending](gone_ gone) noexcept {
                           pending.fill(std::move(gone).take_item());
                           return true;
                       });
        };
        bool const has_passed = channel_->template wait_for_room<Policy>(key_{}, ctx, room_, condition, bound...);
        if (pending.is_none()) {
            waits_->notify_items(key_{}, ctx);
            return Tried{ItemTaken{}};
        }
        item_type left = std::move(pending).expect("the test above found the Box");
        if (has_passed) return Tried{full_{std::move(left)}};
        return Tried{gone_{std::move(left)}};
    }
};

// The one consumer of a parked merge channel of the class Channel (the counts of the waits).
template <class Channel, ::foundation::brand::IsBrand Scope>
class [[nodiscard]][[= ::foundation::linear::linear{}]][[= ::foundation::linear::owes_consume{}]]
                   [[= ::foundation::linear::authority{}]][[= ::foundation::transfer::not_shareable{}]]
    ParkedMergeConsumer final {
    using item_type = typename Channel::value_type;
    using inner_end = typename Channel::inner_channel::ConsumerEnd;

    inner_end inner_;
    ::foundation::ChannelBinding<Channel> channel_;
    // The count on which the consumer waits.  Each condition of a wait reads the binding, which is
    // the guard of a spent end.
    EventCount& items_;

    // The key of the doors through which only the consumer notifies and ends.
    using key_ = ::foundation::algebra::grade_key<ParkedMergeConsumer>;

public:
    using value_type = item_type;
    using channel_type = Channel;
    using brand_type = typename Channel::brand_type;
    using row_discipline = ::fixy::row_discipline::parked_merge_consumer;
    using row_payload = item_type;
    static constexpr ChannelForm channel_form = ChannelForm::merge;
    static constexpr std::size_t channel_capacity = Channel::channel_capacity;
    // A receive touches the lines of the inner receive and the line of one count of room.
    static constexpr std::size_t per_call_working_set =
        saturating_ws_add(inner_end::per_call_working_set, sizeof(EventCount));

    [[nodiscard]] ParkedMergeConsumer(Channel& channel, ::foundation::BindingKey<Channel> key, inner_end&& inner,
                                      EventCount& items) noexcept
        : inner_{std::move(inner)}, channel_{channel, key}, items_{items} {}
    ParkedMergeConsumer(ParkedMergeConsumer const&) = delete("a merge channel has one consumer");
    ParkedMergeConsumer& operator=(ParkedMergeConsumer const&) = delete("a merge channel has one consumer");
    [[nodiscard]] ParkedMergeConsumer(ParkedMergeConsumer&&) noexcept = default;
    ParkedMergeConsumer& operator=(ParkedMergeConsumer&&) = delete("a consumer binds one channel for its life");
    ~ParkedMergeConsumer() = default;

    // The next item, RingEmpty, or StreamEnded after the last item.  Each published tail notifies
    // the room of its lane.
    template <CtxReceivesParked Ctx>
    [[nodiscard]] CRUCIBLE_HOT Received<item_type> try_receive(Ctx const& ctx) & noexcept {
        Channel& channel = *channel_;
        return inner_.try_receive_freeing(
            nondet_of_(ctx), [&channel, &ctx](lane_index_ lane) noexcept { channel.notify_room(key_{}, ctx, lane); });
    }

    // As try_receive, with no value for an empty channel and for the end of the stream.  A stage
    // reads the pole of a handle from this member and from try_push.  A caller that must tell the
    // two apart takes try_receive.
    template <CtxReceivesParked Ctx>
    [[nodiscard]] CRUCIBLE_HOT ::foundation::core::Option<item_type> try_pop(Ctx const& ctx) & noexcept {
        using Popped = ::foundation::core::Option<item_type>;
        return try_receive(ctx).match([](item_type item) noexcept { return Popped::some(std::move(item)); },
                                      [](RingEmpty) noexcept { return Popped{::foundation::core::none}; },
                                      [](StreamEnded) noexcept { return Popped{::foundation::core::none}; });
    }

    // Waits by Policy on items until a receive gives an item or the end of the stream.  The
    // condition of each wait here captures this consumer, so no wait asks its captures
    // (wait_unasked_ of fixy/concurrent/EventCount.h).
    template <WaitPolicy Policy = DefaultSpin, CtxReceivesParked Ctx>
        requires CtxFitsWaitPolicy<Ctx, Policy>
    [[nodiscard]] ::foundation::core::OneOf<item_type, StreamEnded> receive_waiting(Ctx const& ctx) & noexcept {
        return detail::receive_by_waiting<Policy, item_type>(ctx, items_,
                                                             [this, &ctx]() noexcept { return try_receive(ctx); });
    }

    // As receive_waiting, and the wait ends at deadline with RingEmpty.
    template <WaitPolicy Policy = DefaultSpin, CtxReceivesParked Ctx>
        requires CtxFitsWaitPolicy<Ctx, Policy>
    [[nodiscard]] Received<item_type> receive_waiting_until(Ctx const& ctx,
                                                            ::fixy::futex::Deadline const& deadline) & noexcept {
        ::foundation::core::Option<Received<item_type>> got{::foundation::core::none};
        auto condition = [this, &ctx, &got]() noexcept {
            Received<item_type> received = try_receive(ctx);
            if (received.template is<RingEmpty>()) return false;
            got.fill(std::move(received));
            return true;
        };
        static_cast<void>(detail::wait_unasked_<Policy>(ctx, items_, condition, deadline));
        return std::move(got).value_or(Received<item_type>{RingEmpty{}});
    }

    // Waits by Policy on items until a lane holds an item, the stream ended, or deadline passed.
    // The call takes no item, so the caller can do other work before its receive.  It reads a
    // snapshot of the lanes.  After a receive with no item the snapshot counts only items, and
    // after a receive with an item the wait can end at once (the room of a lane).
    template <WaitPolicy Policy = DefaultSpin, CtxReceivesParked Ctx>
        requires CtxFitsWaitPolicy<Ctx, Policy>
    [[nodiscard]] CRUCIBLE_COLD EventWaitEnd wait_for_item_until(Ctx const& ctx,
                                                                 ::fixy::futex::Deadline const& deadline) & noexcept {
        Channel const& channel = *channel_;
        auto const nondet = nondet_of_(ctx);
        return detail::wait_unasked_<Policy>(
            ctx, items_,
            [this, &channel, nondet]() noexcept { return !inner_.empty_approx(nondet) || channel.has_stream_ended(); },
            deadline);
    }

    // Ends the consumer, and then notifies the room of each lane, so each producer that waits
    // learns it (the last touch).  The proof says so.  Complexity: linear in the bound of the lanes.
    template <class Ctx>
        requires ::fixy::futex::CtxMayUseFutex<Ctx>
    auto close(Ctx const& ctx) && noexcept -> ::foundation::EndProof<ParkedMergeConsumer> {
        static_cast<void>(std::move(inner_).close());
        channel_->end_consumer(key_{}, ctx);
        channel_.unbind();
        return {};
    }

    [[nodiscard]] constexpr ::foundation::ChannelIdentity<Channel> channel_identity() const noexcept {
        return channel_.identity();
    }

private:
    using lane_index_ = typename Channel::lane_index;

    template <class Ctx>
    [[nodiscard, gnu::always_inline]] static ::foundation::effects::cap::Nondet nondet_of_(Ctx const& ctx) noexcept {
        return ::foundation::effects::extract_bare_from_ctx<::foundation::effects::Effect::Nondet>(ctx);
    }
};

// The channel (the shape).  Only mint_merge builds one.
template <MergeItem T, LaneCells Cells, LaneCount Most, ::foundation::brand::IsBrand Brand,
          Joins When = Joins::at_the_mint>
    requires detail::slot_scope::SlotCount<static_cast<std::size_t>(Most)>
class[[= ::foundation::transfer::synchronized{}]] ParkedMergeChannel
    : public ::foundation::Pinned<ParkedMergeChannel<T, Cells, Most, Brand, When>> {
    static constexpr std::size_t most_lanes_ = static_cast<std::size_t>(Most);
    using nondet_ = ::foundation::effects::cap::Nondet;

public:
    using inner_channel = MergeChannel<T, Cells, Most, Brand, When>;
    // The last close can be that of a pool, and it wakes the consumer, so the close of a pool takes a
    // context (fixy/concurrent/ProducerPool.h).
    static constexpr bool has_pool = inner_channel::has_pool;
    static constexpr bool wakes_its_waiters = true;
    using value_type = T;
    using brand_type = Brand;
    using row_discipline = ::fixy::row_discipline::parked_merge_channel;
    using row_payload = T;
    static constexpr ChannelForm channel_form = ChannelForm::merge;
    static constexpr std::size_t channel_capacity = inner_channel::channel_capacity;
    // The facts of the channel inside (foundation/alloc/PlaceFacts.h), but a push of a full lane waits
    // for room.  The push door that does not wait gives the item back.
    [[nodiscard]] static consteval ::foundation::alloc::PlaceFacts place_facts() noexcept {
        ::foundation::alloc::PlaceFacts facts = inner_channel::place_facts();
        facts.when_full = ::foundation::alloc::FullAnswer::waits;
        return facts;
    }
    static constexpr ::foundation::alloc::NoLoss no_loss = inner_channel::no_loss;

    // The ends, and what the body of the mint gets after the channel.
    using lane_index = typename inner_channel::lane_index;
    using room_index = ::foundation::core::Index<most_lanes_>;
    template <Generation How>
    using producer_of = ParkedMergeProducer<ParkedMergeChannel, How, Brand>;
    using ProducerEnd = producer_of<Generation::first>;
    using ConsumerEnd = ParkedMergeConsumer<ParkedMergeChannel, Brand>;
    template <Generation How>
    using inner_pool = ProducerPool<inner_channel, How>;
    using PoolEnd = ProducerPool<ParkedMergeChannel, Generation::first>;
    using Producers = ::foundation::core::FixedList<ProducerEnd, most_lanes_>;
    using Rights = detail::merge::RightsOf<has_pool, ConsumerEnd, Producers, PoolEnd>;

    // A channel of one empty lane for each producer.  Only the scope of the channel calls it.
    // Complexity: one allocation, and linear in the cells and in the bound of the lanes.
    ParkedMergeChannel(detail::slot_scope::ScopeKey const& key, detail::merge::LanesOfMint<Most> const& lanes) noexcept
        requires(!has_pool)
        : inner_{key, lanes}, live_ends_{static_cast<std::uint64_t>(lanes.count.raw()) + consumer_weight_} {}
    // A channel with a pool: its lanes, the first producers and the pool.
    ParkedMergeChannel(detail::slot_scope::ScopeKey const& key,
                       detail::merge::LateLanesOfMint<Most> const& lanes) noexcept
        requires has_pool
        : inner_{key, lanes},
          live_ends_{static_cast<std::uint64_t>(lanes.count.first().raw()) + 1 + consumer_weight_} {}

    // A Record of the consumer, the producer of each lane in the order of the lanes, and the pool.
    // The scope calls it one time for a channel.  Complexity: linear in the lanes.
    [[nodiscard]] auto rights_of_each_slot(detail::slot_scope::ScopeKey const& key) noexcept {
        auto const wrap = [this](std::uint32_t lane, typename inner_channel::ProducerEnd producer) noexcept {
            return ProducerEnd{*this, ::foundation::BindingKey<ParkedMergeChannel>{}, std::move(producer),
                               room_of_(lane)};
        };
        if constexpr (has_pool) {
            return ::foundation::core::Record<ConsumerEnd, Producers, PoolEnd>{
                ConsumerEnd{*this, ::foundation::BindingKey<ParkedMergeChannel>{}, inner_.open_consumer(key), items_},
                inner_.template open_producers<Producers>(key, wrap),
                PoolEnd{*this, ::foundation::BindingKey<ParkedMergeChannel>{}, inner_.open_pool(key)}};
        } else {
            return Rights{
                ConsumerEnd{*this, ::foundation::BindingKey<ParkedMergeChannel>{}, inner_.open_consumer(key), items_},
                inner_.template open_producers<Producers>(key, wrap)};
        }
    }

    // Wakes the producer of a lane, after the consumer published the tail of the lane.
    template <class Ctx>
    [[gnu::always_inline]] void notify_room(::foundation::algebra::grade_key<ConsumerEnd> const& /*key*/,
                                            Ctx const& ctx, lane_index lane) noexcept {
        rooms_.at(room_of_(lane.raw())).notify_one(ctx);
    }

    // Wakes the consumer, after a producer pushed an item.
    template <Generation How, class Ctx>
    [[gnu::always_inline]] void
    notify_items(::foundation::algebra::grade_key<ParkedMergeProducer<ParkedMergeChannel, How, Brand>> const& /*key*/,
                 Ctx const& ctx) noexcept {
        items_.notify_one(ctx);
    }

    // Waits on the room of a lane, and gives true when the deadline of bound passed.  The condition
    // captures its producer, so the wait does not ask its captures (wait_unasked_ of
    // fixy/concurrent/EventCount.h).
    template <WaitPolicy Policy, Generation How, class Ctx, class Condition, class... Bound>
    [[nodiscard]] bool
    wait_for_room(::foundation::algebra::grade_key<ParkedMergeProducer<ParkedMergeChannel, How, Brand>> const& /*key*/,
                  Ctx const& ctx, room_index room, Condition& condition, Bound const&... bound) noexcept {
        if constexpr (sizeof...(Bound) == 0) {
            detail::wait_unasked_<Policy>(ctx, rooms_.at(room), condition);
            return false;
        } else {
            return detail::wait_unasked_<Policy>(ctx, rooms_.at(room), condition, bound...)
                == EventWaitEnd::deadline_passed;
        }
    }

    // The steps of a close after the end of its side: the notify, and then the last touch.
    template <Generation How, class Ctx>
    void
    end_producer(::foundation::algebra::grade_key<ParkedMergeProducer<ParkedMergeChannel, How, Brand>> const& /*key*/,
                 Ctx const& ctx) noexcept {
        leave_the_stream_(ctx);
    }
    template <class Ctx>
    void end_consumer(::foundation::algebra::grade_key<ConsumerEnd> const& /*key*/, Ctx const& ctx) noexcept {
        rooms_.notify_each(ctx);
        leave_(consumer_weight_);
    }

    // The doors of a pool (fixy/concurrent/ProducerPool.h).  A pool stands in the count of the stream
    // and in the count of the last touches, and so does each end that it adds.
    template <Generation How>
        requires has_pool
    [[nodiscard]] ProducerPool<ParkedMergeChannel, next_generation(How)>
    split_pool(::foundation::algebra::grade_key<ProducerPool<ParkedMergeChannel, How>> const& /*key*/,
               inner_pool<How>& inner) noexcept {
        static_cast<void>(live_ends_->fetch_add_acq_rel(1));
        return {*this, ::foundation::BindingKey<ParkedMergeChannel>{}, inner.split()};
    }
    template <Generation How>
        requires has_pool
    [[nodiscard]] ::foundation::core::Option<producer_of<next_generation(How)>>
    open_late(::foundation::algebra::grade_key<ProducerPool<ParkedMergeChannel, How>> const& /*key*/,
              inner_pool<How>& inner, nondet_ nondet) noexcept {
        using Joined = producer_of<next_generation(How)>;
        CRUCIBLE_TRY(producer, inner.open(nondet));
        static_cast<void>(live_ends_->fetch_add_acq_rel(1));
        room_index const room = room_of_(producer.lane().raw());
        return ::foundation::core::Option<Joined>::some(
            Joined{*this, ::foundation::BindingKey<ParkedMergeChannel>{}, std::move(producer), room});
    }
    // The count of the last touches answers here, because a producer that left the count of the
    // stream can still notify.  The consumer has a bit of its own there, so a consumer that closed
    // does not look like a producer that did.
    template <Generation How>
        requires has_pool
    [[nodiscard]] bool
    is_only_end(::foundation::algebra::grade_key<ProducerPool<ParkedMergeChannel, How>> const& /*key*/) const noexcept {
        return (live_ends_->load_acquire() & ~consumer_weight_) == 1;
    }
    template <Generation How>
        requires has_pool
    [[nodiscard]] std::size_t
    count_live_producers(::foundation::algebra::grade_key<ProducerPool<ParkedMergeChannel, How>> const& /*key*/,
                         inner_pool<How> const& inner, nondet_ nondet) const noexcept {
        return inner.count_live_producers(nondet);
    }
    template <Generation How, class Ctx>
        requires has_pool
    void end_pool(::foundation::algebra::grade_key<ProducerPool<ParkedMergeChannel, How>> const& /*key*/,
                  inner_pool<How>&& inner, Ctx const& ctx) noexcept {
        static_cast<void>(std::move(inner).close());
        leave_the_stream_(ctx);
    }

    // Gives each Box that is left in a lane to on_rest, as the inner channel does.
    template <class OnRest>
        requires ChannelBox<T>
    void give_rest(detail::slot_scope::ScopeKey const& key, nondet_ nondet, OnRest& on_rest) noexcept {
        CRUCIBLE_FATAL_INVARIANT(has_each_side_ended());
        inner_.give_rest(key, nondet, on_rest);
    }

    // True when each producer ended.  Items can still wait in the lanes.
    [[nodiscard]] bool has_stream_ended() const noexcept { return inner_.has_ended(); }

    // True when each end closed, and no close touches the channel again (the last touch).
    [[nodiscard]] bool has_each_side_ended() const noexcept { return live_ends_->load_acquire() == 0; }

    // The count of the lanes whose producer waits for room, and whether the consumer waits for an
    // item.  Each waiter counts from its last test before the park.  The two are for a test, which
    // reads them to know that a side waits.  A program must not decide by them, because the answer
    // can be old before the caller reads it.  Complexity: linear in the bound of the lanes.
    [[nodiscard]] std::size_t count_parked_lanes(nondet_ nondet) const noexcept {
        std::size_t parked = 0;
        for (::foundation::core::Index<most_lanes_> const lane : ::foundation::core::IndexRange<most_lanes_>{})
            if (rooms_.at(lane).has_waiters(nondet)) ++parked;
        return parked;
    }
    [[nodiscard]] bool has_parked_consumer(nondet_ nondet) const noexcept { return items_.has_waiters(nondet); }

private:
    // What the consumer adds to live_ends_: one, and in a channel with a pool the top bit.
    static constexpr std::uint64_t consumer_weight_ = has_pool ? std::uint64_t{1} << 63 : 1;

    [[nodiscard, gnu::always_inline]] static room_index room_of_(std::uint32_t lane) noexcept {
        return room_index::check(lane).expect("the channel has at most Most lanes");
    }
    // The steps of a producer or of a pool after it left the count of the stream.  The last one
    // wakes a consumer that waits for the end.
    template <class Ctx>
    void leave_the_stream_(Ctx const& ctx) noexcept {
        if (inner_.has_ended()) items_.notify_one(ctx);
        leave_(1);
    }
    // The bits of live_ends_ in which an end of this weight counts.  With no pool, all ends share them.
    [[nodiscard]] static constexpr std::uint64_t bits_of_(std::uint64_t weight) noexcept {
        if (!has_pool) return ~std::uint64_t{0};
        return weight == consumer_weight_ ? consumer_weight_ : ~consumer_weight_;
    }
    void leave_(std::uint64_t weight) noexcept {
        std::uint64_t const live_before = live_ends_->fetch_sub_acq_rel(weight);
        CRUCIBLE_FATAL_INVARIANT((live_before & bits_of_(weight)) != 0);
    }

    inner_channel inner_;
    EventCount items_{};
    EventCountRow<most_lanes_> rooms_{};
    // The producers, the pools and the consumer that did not count their end out, on a line of
    // their own.
    ::foundation::core::CacheLine<::foundation::core::Atomic<std::uint64_t>> live_ends_;
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
};

// The shape of a parked merge channel: lanes of Cells items of T, and at most Most producers.
template <MergeItem T, LaneCells Cells, LaneCount Most>
    requires detail::slot_scope::SlotCount<static_cast<std::size_t>(Most)>
struct ParkedMergeOf final {
    using item_type = T;
    using producer_count = ProducerCount<Most>;
    using lanes_of_mint = detail::merge::LanesOfMint<Most>;
    template <::foundation::brand::IsBrand Brand>
    using channel = ParkedMergeChannel<T, Cells, Most, Brand>;

    // The parts of the same shape with a pool, which Late reads (fixy/concurrent/ProducerPool.h).
    using late_producer_count = JoinCount<Most>;
    using late_lanes_of_mint = detail::merge::LateLanesOfMint<Most>;
    template <::foundation::brand::IsBrand Brand>
    using late_channel = ParkedMergeChannel<T, Cells, Most, Brand, Joins::while_a_pool_lives>;
};

}  // namespace fixy::concurrent
