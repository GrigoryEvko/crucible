#pragma once

// A broadcast channel: one producer whose items go to each of a fixed set of consumers, and
// whose stream ends one time.
//
// A slow consumer stops the producer, so no consumer loses an item (fixy/concurrent/
// BroadcastRing.h).  A consumer that closed does not stop it.  The channel is for rare items,
// such as an update of weights, and for batches.  The header of the ring has its costs.
//
//   using Shape = BroadcastOf<T, LaneCells{1024}, LaneCount{15}>;
//   mint_broadcast<Shape>(alloc, count, [&](auto& channel, auto producer, auto consumers) noexcept {
//       ... one thread owns the producer, and each other thread owns one consumer ...
//   });
//   producer.try_push(item);                  // false when the ring is full
//   producer.try_send(item).match(on_taken, on_full, on_gone);
//   consumer.try_receive().match(on_item, on_empty, on_end);
//   consumer.try_receive_batch(body).match(on_count, on_empty, on_end);
//   std::move(end).close();                   // the end of this side
//
// Ends
//   mint_broadcast gives its body the channel, the one producer and each consumer, all at
//   once.  No other door makes an end.  So the stream has one producer for its life, and no
//   consumer opens after the producer began.  Each end is linear and owes a consume, and its
//   consumer close() gives the EndProof of the end (foundation/EndProof.h).
//   run_beside_rights of fixy/os/ThreadTasks.h asks each thread for that proof.
//   An end holds its position in the ring together with its channel, and no public door takes
//   a position.  So a position never meets the ring of another channel.  Two calls of the
//   mint also give two brands, so the ends of two channels have two types.
//
// Guard of an end
//   An end has a binding of its channel (foundation/ChannelBinding.h) and its position in the ring.
//   A move empties both in its source, and close() empties both in its end.
//   A receive reads the ring first, so a consumer reaches the ring only through its binding.  Each
//   of its doors tests the binding, and a spent consumer ends the process there.  The test is one
//   compare of a pointer that the door loads anyway.
//   A push compares the two counts of its position first, and an emptied position has no room.  The
//   path with no room ends the process for it before it reads the ring.  So a producer pushes
//   through a Ref of the channel, and a push with room pays no test for a spent end.  Only a batch
//   push of no item gives zero before that look.
//   So no spent end reads the ring, also when it outlives the mint.
//
// Lost ends
//   No rule sees an end that is lost in a holder whose own && member returns early (the end of a
//   right of fixy/concurrent/SlotScope.h).  The other side would then wait for ever: a consumer
//   gets no end of the stream, and a full ring frees no cell.  The body of the mint would not
//   return.  So the destructor of an end that did not close ends the process.
//
// Look at each side after the body
//   The words of the ring hold the end of each side.  The mint reads them one time after the
//   body and ends the process if a side did not close.  This is no test of a fact that a type
//   could prove.  A thread that ends itself, as with pthread_exit, runs no destructor of its end,
//   and a thread with an end that did not close could still use the ring that ends with the mint.
//
// End of the stream
//   close() of the producer stores the end in the same word as the count of the items.  So a
//   consumer that reads the end reads the last count with it, and StreamEnded comes after the
//   last item with no second look.  It is the last answer of each receive.
//
// End of the consumers
//   When each consumer closed, the ring still takes items up to the room that the last look of
//   the producer at its consumers found, and those items reach nobody.  Then try_push answers
//   false for ever, and try_send answers ConsumerGone.  That answer is final, because no
//   consumer opens again.  When each consumer closes before the first push, that room is zero,
//   and try_push answers false at once although the ring is empty.  So a loop of try_push alone
//   can go on for ever.  Use try_push in a producer whose consumers live longer, and try_send
//   in each other one.
//
// Order
//   Each consumer gets each item, in the order of the pushes.  One producer gives one order,
//   so no receive takes the tag of Nondet, as with a wire.
//
// Items
//   Each consumer reads the same object in its cell, so an item is Shareable, and it holds no
//   address that a copy would give to a second holder.  A Box is thus no item.
//
// Beside a second channel
//   One thread can hold ends of two channels.  A body that the caller gives up to an inner mint,
//   such as mint_merge, or to with_ends of fixy/concurrent/PermissionedChannel.h owns the ends
//   of this channel that move into it (the body of a scope of fixy/concurrent/SlotScope.h).
//
//   So a farm sends its work through this channel, and its results come back through mint_merge.
//   run_beside_rights gives each worker a Record of its two ends, its consumer of the work and its
//   producer of the results, and asks it for the proof of both.
//
// Order of the ends of a farm
//   A worker closes its producer of the results only after the end of the work.  So the thread
//   that sends closes the producer of the work first, and only then it waits for the end of the
//   results.  In the other order each side waits for the other for ever, and no type sees that.
//
//   While the ring of the work is full, the thread that sends takes results, or a thread of its
//   own takes them.  The thread that sends takes them with try_receive, and it tries the push
//   again after each answer.  With receive_waiting it can wait for ever, because a worker can
//   give no result for an item, and then the push has room while the results stay empty.
//
//   A sender that takes none before its last send is safe only up to W + L + 1 items.  W is the
//   cells of the work, L is the cells of one lane of the results, and a worker holds one item in
//   its hand.  With one more item, the sender waits for the worker, and the worker waits for room
//   in its lane.  The count is for one result for each item, from the start of the farm.  In a
//   subsequent round it holds after each earlier result came back and one receive then answered
//   RingEmpty.  Before that answer, the ring of the results can hold the cells of its last pops
//   back (fixy/concurrent/MergeRing.h), and the count is smaller.
//
//   test_model_channel_farm searches the right order: each execution of one worker with up to
//   four items and of two workers with one item, and those of two workers with two items that
//   have at most one preemption.

#include <fixy/concurrent/BroadcastRing.h>
#include <fixy/concurrent/ChannelEnd.h>
#include <fixy/concurrent/EventCount.h>
#include <fixy/concurrent/LaneRing.h>
#include <fixy/concurrent/MergeRing.h>
#include <fixy/concurrent/PermissionedChannel.h>
#include <fixy/concurrent/SlotScope.h>
#include <fixy/concurrent/WorkingSet.h>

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
#include <foundation/core/DoorGates.h>
#include <foundation/core/Fatal.h>
#include <foundation/core/Index.h>
#include <foundation/core/List.h>
#include <foundation/core/OneOf.h>
#include <foundation/core/Quantity.h>
#include <foundation/core/Record.h>
#include <foundation/core/Ref.h>
#include <foundation/core/Region.h>
#include <foundation/core/RingCells.h>
#include <foundation/core/ScopeMint.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <cstdint>
#include <utility>

// The claims of the carriers of this header that no lattice grades
// (foundation/diag/RowHash.h).
namespace fixy::row_discipline {
struct broadcast_channel;
struct broadcast_producer;
struct broadcast_consumer;
}  // namespace fixy::row_discipline

namespace fixy::concurrent {

// The count of the consumers of a broadcast channel: 1 to Most.  Its bounds stand in the type,
// so the ring takes it with no test.
template <LaneCount Most>
using ConsumerCount = ::foundation::core::Ranged<1, static_cast<std::int64_t>(Most)>;

// An item of a broadcast channel (the items).
template <class T>
concept BroadcastValue =
    ChannelValue<T> && ::foundation::core::RingLendValue<T> && ::foundation::transfer::Shareable<T>;

// The one producer of a broadcast channel of the class Channel (the ends): the binding of its
// channel, and its position in the ring.  Only the channel makes the binding key of the
// constructor.
template <class Channel>
class [[nodiscard]][[= ::foundation::linear::linear{}]][[= ::foundation::linear::owes_consume{}]]
                   [[= ::foundation::linear::authority{}]][[= ::foundation::transfer::not_shareable{}]]
    BroadcastProducer final {
    using item_type = typename Channel::value_type;

    // The channel, until a move or close() empties the binding, and the same channel for a push,
    // which its position guards (the guard of an end).
    ::foundation::ChannelBinding<Channel> channel_;
    ::foundation::core::Ref<Channel, ::foundation::core::stated_brand_t<typename Channel::brand_type>> const ring_;
    typename Channel::producer_position own_;

    // The key of the doors through which only the producer pushes and ends.
    using key_ = ::foundation::algebra::grade_key<BroadcastProducer>;

public:
    using channel_type = Channel;
    using brand_type = typename Channel::brand_type;
    using row_discipline = ::fixy::row_discipline::broadcast_producer;
    using row_payload = item_type;
    static constexpr std::size_t channel_capacity = Channel::channel_capacity;
    // A push touches the position in the producer and the cursor.
    static constexpr std::size_t per_call_working_set = lines_plus_cell_working_set_v<2, item_type>;

    [[nodiscard]] BroadcastProducer(Channel& channel, ::foundation::BindingKey<Channel> key,
                                    typename Channel::producer_position&& own) noexcept
        : channel_{channel, key}, ring_{::foundation::core::to(channel)}, own_{std::move(own)} {}
    BroadcastProducer(BroadcastProducer const&) = delete("a broadcast channel has one producer");
    BroadcastProducer& operator=(BroadcastProducer const&) = delete("a broadcast channel has one producer");
    [[nodiscard]] BroadcastProducer(BroadcastProducer&&) noexcept = default;
    BroadcastProducer& operator=(BroadcastProducer&&) = delete("a producer binds one channel for its life");
    // A producer that is lost ends the process here (the lost ends).
    ~BroadcastProducer() {
        if (channel_.is_bound()) [[unlikely]] {
            ::foundation::core::fatal("the producer of a broadcast channel ended with no close, and its consumers "
                                      "would wait for ever");
        }
    }

    // Pushes the item, or gives false when the ring is full or no consumer is left.
    [[nodiscard]] CRUCIBLE_HOT bool try_push(item_type const& item) noexcept { return ring_->push(key_{}, own_, item); }

    // Pushes the first items of rest that the known room holds, drops them from rest, and gives
    // their count.  The consumers see them at one publish.  Complexity: linear in the items.
    [[nodiscard, gnu::hot]] std::size_t try_push_batch(::foundation::core::View<item_type const>& rest) & noexcept {
        std::size_t const count = ring_->push_batch(key_{}, own_, rest);
        rest = rest.suffix_after(count);
        return count;
    }

    // Pushes the item, and tells a full ring from one with no consumer left (the end of the
    // consumers).  ItemTaken says that the ring holds the item, and no more.
    [[nodiscard]] CRUCIBLE_HOT Sent<ItemTaken> try_send(item_type const& item) & noexcept {
        if (try_push(item)) [[likely]] {
            return Sent<ItemTaken>{ItemTaken{}};
        }
        if (own_.has_no_consumer()) return Sent<ItemTaken>{ConsumerGone{}};
        return Sent<ItemTaken>{LaneFull{}};
    }

    // The batch push with the answers of try_send.  An empty rest gives the count zero.
    // Complexity: linear in the pushed items.
    [[nodiscard, gnu::hot]] Sent<std::size_t>
    try_send_batch(::foundation::core::View<item_type const>& rest) & noexcept {
        std::size_t const count = try_push_batch(rest);
        if (count != 0 || rest.size() == 0) [[likely]] {
            return Sent<std::size_t>{count};
        }
        if (own_.has_no_consumer()) return Sent<std::size_t>{ConsumerGone{}};
        return Sent<std::size_t>{LaneFull{}};
    }

    // Ends the stream after the last item.  The proof says so.  Complexity: one store.
    auto close() && noexcept -> ::foundation::EndProof<BroadcastProducer> {
        channel_->end_producer(key_{}, std::move(own_));
        channel_.unbind();
        return {};
    }

    [[nodiscard]] constexpr ::foundation::ChannelIdentity<Channel> channel_identity() const noexcept {
        return channel_.identity();
    }
};

// One consumer of a broadcast channel of the class Channel (the ends).
template <class Channel>
class [[nodiscard]][[= ::foundation::linear::linear{}]][[= ::foundation::linear::owes_consume{}]]
                   [[= ::foundation::linear::authority{}]][[= ::foundation::transfer::not_shareable{}]]
    BroadcastConsumer final {
    using item_type = typename Channel::value_type;

    // As in the producer.
    ::foundation::ChannelBinding<Channel> channel_;
    typename Channel::consumer_position own_;

    // The key of the doors through which only a consumer receives and ends.
    using key_ = ::foundation::algebra::grade_key<BroadcastConsumer>;

public:
    using channel_type = Channel;
    using brand_type = typename Channel::brand_type;
    using row_discipline = ::fixy::row_discipline::broadcast_consumer;
    using row_payload = item_type;
    static constexpr std::size_t channel_capacity = Channel::channel_capacity;
    // A receive touches the position in the consumer, the cursor and the line of its count.
    static constexpr std::size_t per_call_working_set = lines_plus_cell_working_set_v<3, item_type>;

    [[nodiscard]] BroadcastConsumer(Channel& channel, ::foundation::BindingKey<Channel> key,
                                    typename Channel::consumer_position&& own) noexcept
        : channel_{channel, key}, own_{std::move(own)} {}
    BroadcastConsumer(BroadcastConsumer const&) = delete("a consumer is the one right to its place in the stream");
    BroadcastConsumer&
    operator=(BroadcastConsumer const&) = delete("a consumer is the one right to its place in the stream");
    [[nodiscard]] BroadcastConsumer(BroadcastConsumer&&) noexcept = default;
    BroadcastConsumer& operator=(BroadcastConsumer&&) = delete("a consumer binds one channel for its life");
    // A consumer that is lost ends the process here (the lost ends).
    ~BroadcastConsumer() {
        if (channel_.is_bound()) [[unlikely]] {
            ::foundation::core::fatal("a consumer of a broadcast channel ended with no close, and its producer would "
                                      "wait for ever");
        }
    }

    // A copy of the next item, RingEmpty, or StreamEnded after the last item.
    [[nodiscard]] CRUCIBLE_HOT Received<item_type> try_receive() & noexcept { return channel_->receive(key_{}, own_); }

    // Lends the items that this consumer did not read to body in their cells, and gives their
    // count, RingEmpty, or StreamEnded (the visit in place of the ring).  Complexity: the cost
    // of body.
    template <class Body>
        requires detail::BatchBody<Body, item_type>
    [[nodiscard, gnu::hot]] Received<std::size_t> try_receive_batch(Body&& body) & noexcept {
        return channel_->receive_batch(key_{}, own_, static_cast<Body&&>(body));
    }

    // Waits by Policy until a receive gives an item or the end of the stream.  A producer that
    // notifies events after each push and after its close loses no wake.  Each consumer waits for
    // the same event, so the one wake of events goes to all of them.
    template <WaitPolicy Policy = DefaultSpin, class Ctx>
        requires CtxFitsWaitPolicy<Ctx, Policy>
    [[nodiscard]] ::foundation::core::OneOf<item_type, StreamEnded>
    receive_waiting(Ctx const& ctx, GroupEventCount& events) & noexcept {
        return detail::receive_by_waiting<Policy, item_type>(ctx, events, [this]() noexcept { return try_receive(); });
    }

    // Ends this consumer.  The producer does not wait for it after this call.  The proof says
    // so.  Complexity: one store.
    auto close() && noexcept -> ::foundation::EndProof<BroadcastConsumer> {
        channel_->end_consumer(key_{}, std::move(own_));
        channel_.unbind();
        return {};
    }

    [[nodiscard]] constexpr ::foundation::ChannelIdentity<Channel> channel_identity() const noexcept {
        return channel_.identity();
    }
};

namespace detail::broadcast {

// What the mint gives the constructor of a broadcast channel.
template <LaneCount Most>
struct ConsumersOfMint final {
    ::foundation::effects::Alloc alloc;
    ConsumerCount<Most> count;
};

}  // namespace detail::broadcast

// The channel (the ends).  Only mint_broadcast builds one.  It is the owner of its ring, so
// only its doors make the proof of a side, and each of them takes the key of an end.
template <BroadcastValue T, LaneCells Cells, LaneCount Most, ::foundation::brand::IsBrand Brand>
    requires detail::slot_scope::SlotCount<static_cast<std::size_t>(Most)>
class[[= ::foundation::transfer::synchronized{}]] BroadcastChannel
    : public ::foundation::Pinned<BroadcastChannel<T, Cells, Most, Brand>> {
    using ring_type = BroadcastRing<T, static_cast<std::size_t>(Cells), BroadcastChannel>;
    using producer_proof_ = typename ring_type::producer_proof;
    using consumer_proof_ = typename ring_type::consumer_proof;

public:
    using value_type = T;
    using brand_type = Brand;
    using row_discipline = ::fixy::row_discipline::broadcast_channel;
    using row_payload = T;
    static constexpr std::size_t channel_capacity = ring_type::channel_capacity;
    // The facts of the ring (foundation/alloc/PlaceFacts.h), and the most consumers, each with one
    // line in the block of the counts.
    [[nodiscard]] static consteval ::foundation::alloc::PlaceFacts place_facts() noexcept {
        return ring_type::place_facts();
    }
    static constexpr ::foundation::alloc::NoLoss no_loss = ring_type::no_loss;
    static constexpr ::foundation::core::ElementCount most_rows{static_cast<std::size_t>(Most)};

    // The ends, and what the body of the mint gets after the channel.
    using producer_position = typename ring_type::ProducerPosition;
    using consumer_position = typename ring_type::ConsumerPosition;
    using ProducerEnd = BroadcastProducer<BroadcastChannel>;
    using ConsumerEnd = BroadcastConsumer<BroadcastChannel>;
    using Consumers = ::foundation::core::FixedList<ConsumerEnd, static_cast<std::size_t>(Most)>;
    using Rights = ::foundation::core::Record<ProducerEnd, Consumers>;

    // A channel with an empty ring.  Only the scope of the channel calls it.  Complexity: one
    // allocation, and linear in the cells and in the consumers.
    BroadcastChannel(detail::slot_scope::ScopeKey const& /*key*/,
                     detail::broadcast::ConsumersOfMint<Most> const& given) noexcept
        : ring_{given.alloc, given.count} {}

    // The producer, and each consumer.  The scope calls it one time for a channel, before a
    // second thread has the ring.  Complexity: linear in the consumers.
    [[nodiscard]] Rights rights_of_each_slot(detail::slot_scope::ScopeKey const& /*key*/) noexcept {
        Consumers consumers{};
        for (std::size_t opened = 0; opened < ring_.count_consumers(); ++opened) {
            static_cast<void>(consumers
                                  .append(ConsumerEnd{*this, ::foundation::BindingKey<BroadcastChannel>{},
                                                      ring_.open_next_consumer(consumer_proof_{})})
                                  .expect("the count of the consumers is at most the bound of the list"));
        }
        return Rights{
            ProducerEnd{*this, ::foundation::BindingKey<BroadcastChannel>{}, ring_.open_producer(producer_proof_{})},
            std::move(consumers)};
    }

    // The doors of the one producer.
    [[nodiscard, gnu::always_inline]] bool push(::foundation::algebra::grade_key<ProducerEnd> const& /*key*/,
                                                producer_position& own, T const& item) noexcept {
        return ring_.try_push_proven(producer_proof_{}, own, item);
    }
    [[nodiscard, gnu::always_inline]] std::size_t
    push_batch(::foundation::algebra::grade_key<ProducerEnd> const& /*key*/, producer_position& own,
               ::foundation::core::View<T const> items) noexcept {
        return ring_.try_push_batch_proven(producer_proof_{}, own, items);
    }
    void end_producer(::foundation::algebra::grade_key<ProducerEnd> const& /*key*/, producer_position&& own) noexcept {
        ring_.end_producer_proven(producer_proof_{}, std::move(own));
    }

    // The doors of a consumer.
    [[nodiscard, gnu::always_inline]] Received<T> receive(::foundation::algebra::grade_key<ConsumerEnd> const& /*key*/,
                                                          consumer_position& own) noexcept {
        return ring_.try_read_proven(consumer_proof_{}, own);
    }
    template <class Body>
        requires detail::BatchBody<Body, T>
    [[nodiscard, gnu::always_inline]] Received<std::size_t>
    receive_batch(::foundation::algebra::grade_key<ConsumerEnd> const& /*key*/, consumer_position& own,
                  Body&& body) noexcept {
        return ring_.try_visit_proven(consumer_proof_{}, own, body);
    }
    void end_consumer(::foundation::algebra::grade_key<ConsumerEnd> const& /*key*/, consumer_position&& own) noexcept {
        ring_.end_consumer_proven(consumer_proof_{}, std::move(own));
    }

    // True when the producer and each consumer closed (the look at each side after the body).
    // Complexity: linear in the consumers.
    [[nodiscard]] bool has_each_side_ended() const noexcept { return ring_.has_each_side_ended(); }

private:
    ring_type ring_;
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
};

// The shape of a broadcast channel: a ring of Cells items of T, and at most Most consumers.
template <BroadcastValue T, LaneCells Cells, LaneCount Most>
    requires detail::slot_scope::SlotCount<static_cast<std::size_t>(Most)>
struct BroadcastOf final {
    using item_type = T;
    using consumer_count = ConsumerCount<Most>;
    using consumers_of_mint = detail::broadcast::ConsumersOfMint<Most>;
    template <::foundation::brand::IsBrand Brand>
    using channel = BroadcastChannel<T, Cells, Most, Brand>;
};

// A shape of a broadcast channel, and a body that fits the scope of its channel.
template <class Shape, class Body, class Brand>
concept BroadcastBody = detail::slot_scope::BodyLeavesScope<Body, typename Shape::template channel<Brand>>;

// Builds a broadcast channel of count consumers, calls body(channel, producer, consumers) one
// time, and gives the value of the body, or Unit (the ends).  The pack Refused takes each
// explicit template argument after the shape and refuses it, so no caller names the brand
// of the scope.  Complexity: one allocation, and linear in the cells and in the consumers.
template <class Shape, class... Refused, class Body, ::foundation::brand::IsBrand Fresh = CRUCIBLE_SCOPE_BRAND>
    requires ::foundation::core::NamesNoArgument<Refused...> && detail::slot_scope::ShapeStatesPlaces<Shape, Fresh>
          && BroadcastBody<Shape, Body, Fresh>
[[nodiscard]] CRUCIBLE_INLINE detail::slot_scope::scope_value_t<Body, typename Shape::template channel<Fresh>>
mint_broadcast(::foundation::effects::Alloc alloc, typename Shape::consumer_count count, Body&& body) noexcept {
    return detail::slot_scope::ScopeDoor::run<typename Shape::template channel<Fresh>>(
        typename Shape::consumers_of_mint{alloc, count}, static_cast<Body&&>(body),
        [](auto const& channel, detail::slot_scope::ScopeKey const& /*key*/) noexcept {
            CRUCIBLE_FATAL_INVARIANT(channel.has_each_side_ended());
        });
}

// A body that does not fit the scope, and a shape whose channel states no facts, bind to this
// overload, so the refusal gives the reasons (SecondChoice of fixy/concurrent/SlotScope.h).
template <class Shape, class... Refused, class Body>
    requires ::foundation::core::NamesNoArgument<Refused...>
void mint_broadcast(detail::slot_scope::SecondChoice<::foundation::effects::Alloc> alloc,
                    typename Shape::consumer_count count, Body&& body) =
    delete("mint_broadcast: " CRUCIBLE_SLOT_SCOPE_BODY_REFUSAL CRUCIBLE_SLOT_SCOPE_FACTS_REFUSAL);

}  // namespace fixy::concurrent
