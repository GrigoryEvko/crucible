#pragma once

// A merge channel: a fixed set of producers and one consumer, whose stream ends one
// time.
//
// A producer has two doors for an item.  Use try_push in a stage whose graph ends the
// producers before the consumer: a full lane there always gets room again.  Use try_send
// in each producer that can live longer than its consumer.  It tells a full lane from a
// consumer that is gone, and a loop on try_push never ends there.
//
//   using Shape = MergeOf<T, LaneCells{1024}, LaneCount{14}>;
//   mint_merge<Shape>(alloc, count, [&](auto& channel, auto consumer, auto producers) noexcept {
//       ... each thread owns one producer, and one thread owns the consumer ...
//   });
//   producer.try_push(item);                  // false when the lane is full
//   producer.try_send(item).match(on_taken, on_full, on_gone);
//   std::move(producer).close();              // the end of this producer
//   consumer.try_receive(nondet).match(on_item, on_empty, on_end);
//
// Ends
//   mint_merge gives its body the channel, the one consumer and one producer for each
//   lane, all at once.  No other door makes an end.  So no producer opens after the
//   stream ended, and no lane has two producers.  A late producer would push an item
//   that no receive takes.  Each end is linear and owes a consume, and its consumer
//   close() gives the EndProof of the end (foundation/EndProof.h).
//   The shape Late<MergeOf<...>> also gives a pool, whose owner lets producers join while the
//   channel lives (fixy/concurrent/ProducerPool.h).  A live pool stands in the count of the
//   producers, so there too no producer opens after the end of the stream.
//   run_beside_rights of fixy/os/ThreadTasks.h asks each thread for that proof, so a
//   thread that keeps or loses its producer does not compile.  A producer goes from
//   hand to hand by move, and the next holder goes on in the same lane.
//   The body takes each end by value, and the mint refuses a body that can only look at
//   one (the end of a right of fixy/concurrent/SlotScope.h).  No rule sees an end that
//   ends in a holder whose own && member returns early.  A lost producer would keep the count
//   above zero, so the consumer would get no end.  A lost consumer would store no end, so the
//   items in the lanes would reach nobody, and a send into a full lane would answer LaneFull for
//   ever.  A lost pool would keep the count above zero too.  So the destructor of an end or of a
//   pool that did not close ends the process.
//   The mint also reads the count after the body, and it ends the process when an end or a pool did
//   not close.  A thread that ends itself, as with pthread_exit, runs no destructor of its end, and
//   a thread with an end that did not close could still touch a lane.
//
// End of the consumer
//   The consumer can close before its producers.  After that close, a lane still takes the
//   items that it has room for, and those items reach nobody.  Then try_push answers false
//   for ever, and try_send answers ConsumerGone.  A send reads the end of the consumer only
//   after a push that found the lane full, and it then pushes one more time.  Only a second
//   full lane gives ConsumerGone, so it is final:
//     1. Each publish of a tail by the consumer comes before its close().
//     2. The last step of close() stores the end of the consumer with release order.
//     3. The send reads that end with acquire order, so the read comes after each publish
//        of a tail.
//     4. The second push loads a tail that no step changes any more.  If the lane is full
//        there, no later push finds room.
//   Without the second push, a send can answer ConsumerGone and the next one ItemTaken: the
//   consumer can make room and close between the push and the read.
//
// End of the stream
//   The channel counts its live producers.  The count starts at the count of the
//   mint.  Each close takes one from it, and only the owner of a live pool adds to it.
//   So the count that reached zero stays zero.  The receive reads it only after a walk
//   of the lanes that found no item.  With the count at zero, the receive walks the
//   lanes one more time, and only an empty second walk gives StreamEnded.  No item is
//   lost:
//     1. The last push of a producer publishes the head of its lane with release order.
//     2. close() then takes one from the count with a read-modify-write.  It comes after the
//        push in the order of the producer.  Its release half is necessary here.  Its
//        acquire half is not, but Atomic has no such step with release order alone.
//     3. The consumer reads zero with acquire order.  The last step wrote the zero, and
//        each step is a read-modify-write, so the last one is in the release sequence of
//        each step before it.  The read thus comes after the step of each producer, and
//        so after each push.
//     4. The second walk comes after that read, so it loads a head at least as new as
//        the last push of each lane, and it finds each item that is left.
//   The first walk alone does not prove it.  A producer can push into a lane that the
//   walk left, and close, before the consumer reads the count.
//   The count never leaves zero, so StreamEnded is the last answer of each receive.
//
// Answer of a receive and of a send
//   try_send gives a Sent, whose match has an arm for an item that the lane took, for a
//   full lane and for a consumer that is gone.
//   A receive gives a Received (fixy/concurrent/ChannelEnd.h), whose match has an arm for
//   an item, for an empty ring and for the end of the stream.
//
// Count of the producers
//   The caller gives the count to the mint as a ProducerCount, from 1 to the LaneCount
//   of the shape.  A Ranged with bounds inside that range converts with no test, and
//   a plain number goes through ProducerCount::check.  The memory of the lanes follows
//   the count of the mint: they stand in one block of the heap (the lane block of
//   fixy/concurrent/MergeRing.h).  So the mint takes the token of the allocation, and no
//   push and no receive allocates.
//   The bound of the type costs only the list of the producers that the body gets, 32
//   bytes for each place, and the frames of run_beside_rights.  It is at most max_slots
//   of fixy/concurrent/SlotScope.h.
//
// Life of the channel
//   The channel lives in the frame of the mint, and the lanes end with it.  The last
//   touch of a producer is its step of the count in close(), and the last touch of the
//   consumer is the store of its end in close().  The body consumes each
//   end, or it gives the end to a thread door that joins the thread before the door
//   returns.  So each last touch comes before the return of the body, and the channel
//   ends after that return.  A value that the consumer left ends with the lanes.
//
// Channel of Boxes
//   using Shape = MergeOf<Box<T>, LaneCells{1024}, LaneCount{14}>;
//   mint_merge<Shape>(alloc, nondet, count, on_rest, body);
//   A shape whose item is a Box moves the Box: a push gives the address of its object to a
//   lane, and a receive gives a Box of the same object.  No byte of the object moves.
//   Each Box has one holder at each time, and it goes to one of three places:
//     - to a receive of the consumer
//     - back to its producer, from a try_push or a try_send that the lane refused
//     - to on_rest, when the consumer closed before it received the Box
//   A lane takes items after the close of the consumer (the end of the consumer), so a Box
//   can be left there on a correct path.  on_rest has no preset, so each caller says what
//   happens to such a Box.  A body that only drops it is [](Box<T>) noexcept {}.
//   on_rest takes the Box by value or by &&, so that it can own it.  An on_rest that takes
//   the Box by && and does not move it leaves the end of the object to the mint.
//   It runs one time for each Box, so no capture of it can keep a borrow for its next call.
//   After the body, the thread of the mint pops each lane until the lanes are empty, and it
//   gives each Box to on_rest.  First it reads that each end closed.  No rule sees an end
//   that is lost in a holder, and a thread with such an end could take the same Box.
//   Those reads have acquire order.  They come after the last push of each producer and
//   after the last pop of the consumer, so the walk is alone and it finds each Box.
//   Which Boxes are left reads the schedule, so the mint takes the tag of Nondet.
//   A cell of a lane holds the sealed word of a Box (the word of a Box of
//   foundation/core/Ref.h), and the class of the channel is the authority of its words.  So
//   no code outside the channel opens a cell, and a cell of one channel does not open in
//   another one.  The channel opens a cell only after a pop took it out of its lane, or
//   after a push that did not copy it.  The object of a Box is Sendable and holds no
//   borrow, and it is not linear.
//
// Brand of the ends
//   Each producer and the consumer take the brand of the scope as an argument of their own.  So
//   wait_for and push_waiting of fixy/concurrent take an end as the object that they lend to
//   their condition, and a const closure can hold a Ref of an end.  Only the scope of the mint makes
//   an end of that brand, so no body can put a borrow of its own local into one (LentArgument of
//   foundation/core/CaptureStore.h).  A condition takes the end as its parameter and captures no
//   Ref of it, because it could consume the end through the Ref.
//
// Order
//   The items of one producer come in the order of its pushes.  The order across the
//   producers reads the schedule, so each receive takes the tag of Nondet (the order
//   of a receive of fixy/concurrent/MergeRing.h).
//
// Costs
//   A push is the push of one SPSC ring, with no other test: the producer binds its
//   lane.  A send that finds room is the same push.  A send into a full lane loads the end
//   of the consumer, on a line that changes only when an end closes.
//   A receive that finds an item reads no count.  An empty receive reads the
//   head of each lane and then the count.  The step of the count in close() is the only
//   read-modify-write of a producer.

#include <fixy/concurrent/ChannelEnd.h>
#include <fixy/concurrent/EventCount.h>
#include <fixy/concurrent/LaneRing.h>
#include <fixy/concurrent/MergeRing.h>
#include <fixy/concurrent/PermissionedChannel.h>
#include <fixy/concurrent/ProducerPool.h>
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
#include <foundation/core/Atomic.h>
#include <foundation/core/AtomicBitSet.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Convert.h>
#include <foundation/core/DoorGates.h>
#include <foundation/core/Fatal.h>
#include <foundation/core/Index.h>
#include <foundation/core/List.h>
#include <foundation/core/OneOf.h>
#include <foundation/core/Record.h>
#include <foundation/core/Ref.h>
#include <foundation/core/Region.h>
#include <foundation/core/ScopeMint.h>
#include <foundation/effects/Effect.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <utility>

// The claims of the carriers of this header that no lattice grades
// (foundation/diag/RowHash.h).
namespace fixy::row_discipline {
struct merge_channel;
struct merge_producer;
struct merge_box_producer;
struct merge_consumer;
}  // namespace fixy::row_discipline

namespace fixy::concurrent {

// The count of the producers of a merge channel: 1 to Most (the count of the producers).
template <LaneCount Most>
using ProducerCount = ::foundation::core::Ranged<1, static_cast<std::int64_t>(Most)>;

// When a producer can join a merge channel: only at the mint, or also later through a pool
// (fixy/concurrent/ProducerPool.h).
enum class Joins : std::uint8_t {
    at_the_mint,
    while_a_pool_lives,
};

namespace detail::merge {

// Whether a lane can carry a type as a Box (the channel of Boxes).
template <class T>
inline constexpr bool is_channel_box_v = false;
template <::foundation::core::DroppableBoxPayload T>
    requires ::foundation::transfer::Sendable<T> && ::foundation::transfer::SendableOwned<T>
inline constexpr bool is_channel_box_v<::foundation::core::Box<T>> = true;

// The cell of an item in a lane: a value is its own cell, and a Box has the sealed word of
// its channel.
template <class T, class Channel>
struct CellOf final {
    using type = T;
};
template <class T, class Channel>
struct CellOf<::foundation::core::Box<T>, Channel> final {
    using type = ::foundation::core::BoxCell<T, Channel>;
};

// The end of the process for a producer of each kind that is lost (the ends).
[[noreturn]] CRUCIBLE_COLD inline void end_for_a_lost_producer_() noexcept {
    ::foundation::core::fatal("a producer of a merge channel ended with no close, and its consumer would wait for "
                              "ever");
}

}  // namespace detail::merge

// A Box that a merge channel moves (the channel of Boxes).
template <class T>
concept ChannelBox = detail::merge::is_channel_box_v<T>;

// The item of a merge channel: a value, or a Box.
template <class T>
concept MergeItem = ChannelValue<T> || ChannelBox<T>;

// One producer of a merge channel of the class Channel (the ends): the writer of its
// lane and the binding of its channel.  Only the channel makes the binding key of the
// constructor.  Scope is the brand of the scope of the mint.  It is an argument of the
// class itself, so the store check reads an end as a loan of that scope, and a wait and a
// closure can borrow it (the brand of the ends).  How is the generation of a producer that a pool
// opened (the generations of fixy/concurrent/ProducerPool.h).
template <class Channel, Generation How, ::foundation::brand::IsBrand Scope>
class [[nodiscard]][[= ::foundation::linear::linear{}]][[= ::foundation::linear::owes_consume{}]]
                   [[= ::foundation::linear::authority{}]][[= ::foundation::transfer::not_shareable{}]]
    MergeProducer final {
    using item_type = typename Channel::value_type;

    ::foundation::ChannelBinding<Channel> channel_;
    typename Channel::lane_writer lane_;
    // The index of the lane in a channel with a pool, and nothing in each other one.
    [[no_unique_address]] typename Channel::lane_name name_;

    // The key of the door through which only a producer ends.
    using key_ = ::foundation::algebra::grade_key<MergeProducer>;

public:
    using channel_type = Channel;
    using brand_type = typename Channel::brand_type;
    using row_discipline = ::fixy::row_discipline::merge_producer;
    using row_payload = item_type;
    static constexpr ChannelForm channel_form = ChannelForm::merge;
    static constexpr Generation generation = How;
    static constexpr std::size_t channel_capacity = Channel::channel_capacity;
    // A push touches the position in the producer and the head of its lane.
    static constexpr std::size_t per_call_working_set = lines_plus_cell_working_set_v<2, item_type>;

    [[nodiscard]] MergeProducer(Channel& channel, ::foundation::BindingKey<Channel> key,
                                typename Channel::lane_writer&& lane, typename Channel::lane_name name) noexcept
        : channel_{channel, key}, lane_{std::move(lane)}, name_{name} {}
    MergeProducer(MergeProducer const&) = delete("a producer is the one right to push into its lane");
    MergeProducer& operator=(MergeProducer const&) = delete("a producer is the one right to push into its lane");
    [[nodiscard]] MergeProducer(MergeProducer&&) noexcept = default;
    MergeProducer& operator=(MergeProducer&&) = delete("a producer binds one channel for its life");
    // A producer that is lost ends the process here (the ends).
    ~MergeProducer() {
        if (channel_.is_bound()) [[unlikely]]
            detail::merge::end_for_a_lost_producer_();
    }

    // Pushes the item, or gives false when the lane is full.  A stage reads the pole of
    // a handle from this member and from try_pop, so the two have no ref-qualifier.
    [[nodiscard]] CRUCIBLE_HOT bool try_push(item_type const& item) noexcept { return lane_.try_push(item); }

    // Pushes the first items of rest that the free cells of the lane hold, drops them
    // from rest, and gives their count.  The consumer sees them at one publish.
    // Complexity: linear in the pushed items.
    [[nodiscard, gnu::hot]] std::size_t try_push_batch(::foundation::core::View<item_type const>& rest) & noexcept {
        return lane_.try_push_batch(rest);
    }

    // Pushes the item, and tells a full lane from a consumer that is gone (the end of the
    // consumer).  ItemTaken says that the lane holds the item, and no more: an item that
    // the lane took after the close of the consumer reaches nobody.
    [[nodiscard]] CRUCIBLE_HOT Sent<ItemTaken> try_send(item_type const& item) & noexcept {
        if (lane_.try_push(item)) [[likely]] {
            return Sent<ItemTaken>{ItemTaken{}};
        }
        if (!channel_->has_consumer_ended()) return Sent<ItemTaken>{LaneFull{}};
        if (lane_.try_push(item)) return Sent<ItemTaken>{ItemTaken{}};
        return Sent<ItemTaken>{ConsumerGone{}};
    }

    // The batch push with the answers of try_send: the count of the items that the lane
    // took, LaneFull or ConsumerGone.  The items of that count can reach nobody too.  An
    // empty rest gives the count zero.  Complexity: linear in the pushed items.
    [[nodiscard, gnu::hot]] Sent<std::size_t>
    try_send_batch(::foundation::core::View<item_type const>& rest) & noexcept {
        std::size_t count = lane_.try_push_batch(rest);
        if (count != 0 || rest.size() == 0) [[likely]] {
            return Sent<std::size_t>{count};
        }
        if (!channel_->has_consumer_ended()) return Sent<std::size_t>{LaneFull{}};
        count = lane_.try_push_batch(rest);
        if (count != 0) return Sent<std::size_t>{count};
        return Sent<std::size_t>{ConsumerGone{}};
    }

    // Ends this producer of the stream (the end of the stream).  The proof says so.
    // Complexity: one read-modify-write, and two in a channel with a pool.
    auto close() && noexcept -> ::foundation::EndProof<MergeProducer> {
        std::move(lane_).end();
        channel_->end_producer(key_{}, name_);
        channel_.unbind();
        return {};
    }

    // The index of the lane, for the parked channel that holds this producer.
    [[nodiscard]] typename Channel::lane_index lane() const noexcept
        requires(Channel::has_pool)
    {
        return name_;
    }

    [[nodiscard]] constexpr ::foundation::ChannelIdentity<Channel> channel_identity() const noexcept {
        return channel_.identity();
    }
};

// One producer of a merge channel of Boxes (the channel of Boxes).  It is a MergeProducer
// whose doors take a Box and give it back when the lane has no room.
template <class Channel, Generation How, ::foundation::brand::IsBrand Scope>
class [[nodiscard]][[= ::foundation::linear::linear{}]][[= ::foundation::linear::owes_consume{}]]
                   [[= ::foundation::linear::authority{}]][[= ::foundation::transfer::not_shareable{}]]
    MergeBoxProducer final {
    using item_type = typename Channel::value_type;

    ::foundation::ChannelBinding<Channel> channel_;
    typename Channel::lane_writer lane_;
    // As in MergeProducer.
    [[no_unique_address]] typename Channel::lane_name name_;

    // The key of the doors through which only a producer seals a Box and ends.
    using key_ = ::foundation::algebra::grade_key<MergeBoxProducer>;

public:
    using channel_type = Channel;
    using brand_type = typename Channel::brand_type;
    using row_discipline = ::fixy::row_discipline::merge_box_producer;
    using row_payload = item_type;
    static constexpr ChannelForm channel_form = ChannelForm::merge;
    static constexpr std::size_t channel_capacity = Channel::channel_capacity;
    // A push touches the lines of the push of a value, and not the object of the Box.
    static constexpr std::size_t per_call_working_set = lines_plus_cell_working_set_v<2, item_type>;

    [[nodiscard]] MergeBoxProducer(Channel& channel, ::foundation::BindingKey<Channel> key,
                                   typename Channel::lane_writer&& lane, typename Channel::lane_name name) noexcept
        : channel_{channel, key}, lane_{std::move(lane)}, name_{name} {}
    MergeBoxProducer(MergeBoxProducer const&) = delete("a producer is the one right to push into its lane");
    MergeBoxProducer& operator=(MergeBoxProducer const&) = delete("a producer is the one right to push into its lane");
    [[nodiscard]] MergeBoxProducer(MergeBoxProducer&&) noexcept = default;
    MergeBoxProducer& operator=(MergeBoxProducer&&) = delete("a producer binds one channel for its life");
    // As in MergeProducer.
    ~MergeBoxProducer() {
        if (channel_.is_bound()) [[unlikely]]
            detail::merge::end_for_a_lost_producer_();
    }

    // Gives the Box to the lane.  The result is empty when the lane took it, and holds the
    // same Box when the lane was full.  A full lane copied no cell, so the open of the cell
    // gives the one Box back.
    [[nodiscard]] CRUCIBLE_HOT ::foundation::core::Option<item_type> try_push(item_type&& box) noexcept {
        typename Channel::cell_type cell = Channel::seal(key_{}, std::move(box));
        if (lane_.try_push(cell)) [[likely]] {
            return ::foundation::core::none;
        }
        return ::foundation::core::Option<item_type>::some(Channel::take_back(key_{}, std::move(cell)));
    }

    // Gives the Box to the lane, and tells a full lane from a consumer that is gone (the end
    // of the consumer).  Each refusal holds the same Box.
    [[nodiscard]] CRUCIBLE_HOT SentOrBack<item_type> try_send(item_type&& box) & noexcept {
        using Answer = SentOrBack<item_type>;
        typename Channel::cell_type cell = Channel::seal(key_{}, std::move(box));
        if (lane_.try_push(cell)) [[likely]] {
            return Answer{ItemTaken{}};
        }
        if (!channel_->has_consumer_ended()) {
            return Answer{GivenBack<LaneFull, item_type>{Channel::take_back(key_{}, std::move(cell))}};
        }
        if (lane_.try_push(cell)) return Answer{ItemTaken{}};
        return Answer{GivenBack<ConsumerGone, item_type>{Channel::take_back(key_{}, std::move(cell))}};
    }

    // Ends this producer of the stream (the end of the stream).  The proof says so.
    // Complexity: one read-modify-write, and two in a channel with a pool.
    auto close() && noexcept -> ::foundation::EndProof<MergeBoxProducer> {
        std::move(lane_).end();
        channel_->end_producer(key_{}, name_);
        channel_.unbind();
        return {};
    }

    // The index of the lane, for the parked channel that holds this producer.
    [[nodiscard]] typename Channel::lane_index lane() const noexcept
        requires(Channel::has_pool)
    {
        return name_;
    }

    [[nodiscard]] constexpr ::foundation::ChannelIdentity<Channel> channel_identity() const noexcept {
        return channel_.identity();
    }
};

// The one consumer of a merge channel of the class Channel (the ends).
template <class Channel, ::foundation::brand::IsBrand Scope>
class [[nodiscard]][[= ::foundation::linear::linear{}]][[= ::foundation::linear::owes_consume{}]]
                   [[= ::foundation::linear::authority{}]][[= ::foundation::transfer::not_shareable{}]]
    MergeConsumer final {
    using item_type = typename Channel::value_type;
    using nondet_ = ::foundation::effects::cap::Nondet;

    ::foundation::ChannelBinding<Channel> channel_;

    // The key of the doors through which only the consumer receives.
    using key_ = ::foundation::algebra::grade_key<MergeConsumer>;

public:
    using channel_type = Channel;
    using brand_type = typename Channel::brand_type;
    using row_discipline = ::fixy::row_discipline::merge_consumer;
    using row_payload = item_type;
    static constexpr ChannelForm channel_form = ChannelForm::merge;
    static constexpr std::size_t channel_capacity = Channel::channel_capacity;
    // A receive touches the cursor, the position beside the lane of the cursor, the
    // head of that lane, and the count of the producers after an empty walk.
    static constexpr std::size_t per_call_working_set = lines_plus_cell_working_set_v<4, item_type>;

    [[nodiscard]] constexpr MergeConsumer(Channel& channel, ::foundation::BindingKey<Channel> key) noexcept
        : channel_{channel, key} {}
    MergeConsumer(MergeConsumer const&) = delete("a merge channel has one consumer");
    MergeConsumer& operator=(MergeConsumer const&) = delete("a merge channel has one consumer");
    [[nodiscard]] constexpr MergeConsumer(MergeConsumer&&) noexcept = default;
    MergeConsumer& operator=(MergeConsumer&&) = delete("a consumer binds one channel for its life");
    // A consumer that is lost ends the process here (the ends).
    constexpr ~MergeConsumer() {
        if (channel_.is_bound()) [[unlikely]] {
            ::foundation::core::fatal("the consumer of a merge channel ended with no close, and its producers would "
                                      "wait for ever");
        }
    }

    // The next item, or no value when a walk of the lanes finds none.  It tells an
    // empty ring from the end of the stream for no caller: try_receive does.
    [[nodiscard]] CRUCIBLE_HOT ::foundation::core::Option<item_type> try_pop(nondet_ nondet) noexcept {
        return channel_->try_pop(key_{}, nondet);
    }

    // The next item, RingEmpty, or StreamEnded after the last item.
    [[nodiscard]] CRUCIBLE_HOT Received<item_type> try_receive(nondet_ nondet) & noexcept {
        return channel_->try_receive(key_{}, nondet);
    }

    // What the next receive gives, with no receive: an item that waits, RingEmpty, or
    // StreamEnded after the last item.  A session asks it before it picks its branch
    // (fixy/channels/SubstrateSessionBridge.h).  Complexity: linear in the lanes.
    [[nodiscard]] Received<ItemWaits> look(nondet_ nondet) & noexcept { return channel_->look(key_{}, nondet); }

    // As try_receive, and it calls freed with the index of each lane after it published the
    // tail of that lane (the room of fixy/concurrent/MergeRing.h).  A producer of the lane then
    // finds room.
    template <class Freed>
        requires MergeFreedCall<Freed, typename Channel::lane_index>
    [[nodiscard]] CRUCIBLE_HOT Received<item_type> try_receive_freeing(nondet_ nondet, Freed&& freed) & noexcept {
        return channel_->try_receive_freeing(key_{}, nondet, freed);
    }
    template <class Freed>
        requires StoringFreedCall<Freed, typename Channel::lane_index>
    void try_receive_freeing(nondet_, Freed&&) & = delete(CRUCIBLE_STORING_BODY_REFUSAL);

    // Lends the next items of one lane to body in their cells, and gives their count,
    // RingEmpty, or StreamEnded (the batches of fixy/concurrent/PermissionedChannel.h).  A
    // body can copy each cell that it reads, and a copy of the cell of a Box is a second
    // holder of its object, so a channel of Boxes has no such door.
    // Complexity: the cost of body, and linear in the lanes.
    template <class Body>
        requires ChannelValue<item_type> && detail::BatchBody<Body, item_type>
    [[nodiscard, gnu::hot]] Received<std::size_t> try_receive_batch(nondet_ nondet, Body&& body) & noexcept {
        return channel_->try_receive_batch(key_{}, nondet, static_cast<Body&&>(body));
    }

    // Waits by Policy until a receive gives an item or the end of the stream.  The
    // condition of the wait is a receive, so a producer that notifies events after each
    // push and after its close loses no wake.  The close of a pool can be the last one of
    // the stream, so the holder of a pool notifies events after that close too.
    template <WaitPolicy Policy = DefaultSpin, class Ctx>
        requires CtxFitsWaitPolicy<Ctx, Policy>
    [[nodiscard]] ::foundation::core::OneOf<item_type, StreamEnded> receive_waiting(Ctx const& ctx, EventCount& events,
                                                                                    nondet_ nondet) & noexcept {
        return detail::receive_by_waiting<Policy, item_type>(ctx, events,
                                                             [this, nondet]() noexcept { return try_receive(nondet); });
    }

    // Ends the consumer, and a send of a producer then learns it (the end of the
    // consumer).  The proof says so.  A value that is still in a lane ends with the
    // channel, and a Box there goes to on_rest (the channel of Boxes).  Complexity: one store.
    auto close() && noexcept -> ::foundation::EndProof<MergeConsumer> {
        channel_->end_consumer(key_{});
        channel_.unbind();
        return {};
    }

    // Snapshots of the lanes, for telemetry.
    [[nodiscard]] bool empty_approx(nondet_ nondet) const noexcept { return channel_->empty_approx(nondet); }
    [[nodiscard]] std::size_t size_approx(nondet_ nondet) const noexcept { return channel_->size_approx(nondet); }

    [[nodiscard]] constexpr ::foundation::ChannelIdentity<Channel> channel_identity() const noexcept {
        return channel_.identity();
    }
};

namespace detail::merge {

// What the mint gives the constructor of a merge channel.
template <LaneCount Most>
struct LanesOfMint final {
    ::foundation::effects::Alloc alloc;
    ProducerCount<Most> count;
};
// The same for a channel with a pool.
template <LaneCount Most>
struct LateLanesOfMint final {
    ::foundation::effects::Alloc alloc;
    JoinCount<Most> count;
};

// What the body of the mint gets after the channel: the consumer and the first producers, and also
// the pool of a channel that has one.  A pool reads its channel, so its rights are a RightList (the
// object of a scope of fixy/concurrent/SlotScope.h).
template <bool HasPool, class Consumer, class Producers, class Pool>
using RightsOf = std::conditional_t<HasPool, detail::slot_scope::RightList<Consumer, Producers, Pool>,
                                    ::foundation::core::Record<Consumer, Producers>>;

// What a producer keeps of its lane beside the writer: nothing, or the index that its close gives
// back.
struct NoLaneName final {};

// The lanes that open() of a pool does not take (the lanes of fixy/concurrent/ProducerPool.h):
// each lane with a producer, and each place past the count of the lanes.  A channel with no pool
// has none of it.
struct NoLanesInUse final {};
template <LaneCount Most>
class LanesInUse final {
    static constexpr std::size_t most_ = static_cast<std::size_t>(Most);
    // Pools write the set, and closes of producers.  No push and no receive reads its line.
    alignas(64)::foundation::core::AtomicBitSet<most_> in_use_{};

public:
    explicit LanesInUse(JoinCount<Most> count) noexcept {
        for (::foundation::core::Index<most_> const lane : ::foundation::core::IndexRange<most_>{})
            if (lane.raw() < count.first().raw() || lane.raw() >= count.lanes().raw()) in_use_.set(lane);
    }

    // The first free lane, which is then in use.  The read-modify-write reads the one of give_back,
    // so the end of the producer before comes before the next one opens.
    [[nodiscard]] ::foundation::core::Option<MintedLane> take_first_free() noexcept {
        CRUCIBLE_TRY(lane, in_use_.claim_first_absent());
        // An index below Most fits the 32 bits of a lane.
        return ::foundation::core::Option<MintedLane>::some(
            MintedLane{::foundation::core::wrapping_narrow<std::uint32_t>(lane.raw())});
    }
    void give_back(MintedLane lane) noexcept {
        in_use_.reset(::foundation::core::Index<most_>::check(lane.raw()).expect("the lane is below the bound"));
    }
    // The count of the lanes with a producer, in a channel of this count of lanes.  Each place past
    // the lanes stays in the set, so the count is never below zero.
    [[nodiscard]] std::size_t count_held(std::size_t lanes) const noexcept {
        return in_use_.snapshot().size() - (most_ - lanes);
    }
};

// Whether the consumer of a merge channel closed.
enum class ConsumerState : std::uint64_t {
    receives = 0,
    gone = 1,
};

// The ends of the two sides of a merge channel.  Each close writes them one time.  The
// consumer reads the count of the live producers after an empty walk, and a producer reads
// the state of the consumer after a send into a full lane.  A live pool stands in the count as a
// producer does.
class EndsOfSides final {
    ::foundation::core::Atomic<std::uint64_t> live_producers_;
    ::foundation::core::Atomic<ConsumerState> consumer_{ConsumerState::receives};

public:
    explicit EndsOfSides(std::uint64_t producers) noexcept : live_producers_{producers} {}

    [[nodiscard]] std::uint64_t live_producers() const noexcept { return live_producers_.load_acquire(); }
    [[nodiscard]] bool has_consumer_ended() const noexcept { return consumer_.load_acquire() == ConsumerState::gone; }

    // One producer or one pool more.  Only the holder of a live pool calls it, so the count is not
    // zero.
    void add_producer() noexcept {
        std::uint64_t const live_before = live_producers_.fetch_add_acq_rel(1);
        CRUCIBLE_FATAL_INVARIANT(live_before != 0);
    }
    // The step of a producer that ends (the end of the stream).
    void end_producer() noexcept {
        std::uint64_t const live_before = live_producers_.fetch_sub_acq_rel(1);
        CRUCIBLE_FATAL_INVARIANT(live_before != 0);
    }
    // The store of the consumer that ends (the end of the consumer).
    void end_consumer() noexcept { consumer_.store_release(ConsumerState::gone); }
};

// The receive of the end of the stream (the end of the stream): walk gives the next item
// of the lanes or no value, and has_ended tells whether the count is zero.  The read of
// the count comes after a walk with no item, and the walk after that read decides.  The
// two walks are the turns of one loop, because a walk of a batch holds the body of the
// caller.  The two callables are parameters, so the check file of this header drives the
// loop with a script of their answers.
template <class T, class Walk, class HasEnded>
[[nodiscard, gnu::always_inline]] constexpr Received<T> receive_from_(Walk const& walk,
                                                                      HasEnded const& has_ended) noexcept {
    bool has_seen_the_end = false;
    for (;;) {
        ::foundation::core::Option<T> got = ::foundation::linear::call_lent(walk);
        if (got.is_some()) [[likely]] {
            return Received<T>{std::move(got).expect("the test above found an item")};
        }
        if (has_seen_the_end) return Received<T>{StreamEnded{}};
        if (!::foundation::linear::call_lent(has_ended)) return Received<T>{RingEmpty{}};
        has_seen_the_end = true;
    }
}

}  // namespace detail::merge

// The channel (the ends).  Only mint_merge builds one.
template <MergeItem T, LaneCells Cells, LaneCount Most, ::foundation::brand::IsBrand Brand,
          Joins When = Joins::at_the_mint>
    requires detail::slot_scope::SlotCount<static_cast<std::size_t>(Most)>
class[[= ::foundation::transfer::synchronized{}]] MergeChannel
    : public ::foundation::Pinned<MergeChannel<T, Cells, Most, Brand, When>> {
public:
    // What a lane holds for an item (the channel of Boxes).
    using cell_type = typename detail::merge::CellOf<T, MergeChannel>::type;
    // True for a channel whose mint gives a pool (fixy/concurrent/ProducerPool.h).  No close of this
    // channel wakes a thread, so no pool of it takes a context.
    static constexpr bool has_pool = When == Joins::while_a_pool_lives;
    static constexpr bool wakes_its_waiters = false;

private:
    using ring_type = MergeRing<cell_type, Cells, lanes_of_the_mint, MergeChannel>;
    using nondet_ = ::foundation::effects::cap::Nondet;
    using lanes_in_use_type =
        std::conditional_t<has_pool, detail::merge::LanesInUse<Most>, detail::merge::NoLanesInUse>;

public:
    using value_type = T;
    using brand_type = Brand;
    using row_discipline = ::fixy::row_discipline::merge_channel;
    using row_payload = T;
    static constexpr ChannelForm channel_form = ChannelForm::merge;
    // The items that the channel always has room for: one lane.
    static constexpr std::size_t channel_capacity = ring_type::channel_capacity;
    // The facts of the channel as a part that holds items (foundation/alloc/PlaceFacts.h).  The
    // mint opens at most Most lanes.  The consumer holds back the pops of a lane before the publish of
    // its tail, and the items that a batch receive lends to its body.  A push that a full lane refuses
    // leaves its item with the producer.
    [[nodiscard]] static consteval ::foundation::alloc::PlaceFacts place_facts() noexcept {
        using ::foundation::alloc::SideCount;
        using ::foundation::core::ElementCount;
        constexpr std::size_t held = ring_type::tail_interval - 1 + ring_type::visit_bound;
        return ::foundation::alloc::PlaceFacts{
            .places = ElementCount{channel_capacity * static_cast<std::size_t>(Most)},
            .starters = Most == LaneCount{1} && !has_pool ? SideCount::one : SideCount::many,
            .enders = SideCount::one,
            .order = ::foundation::alloc::EndOrder::first_in_first_out,
            .when_full = ::foundation::alloc::FullAnswer::refuses,
            .held_by_ender = ElementCount{::foundation::core::min(held, channel_capacity)},
        };
    }
    static constexpr ::foundation::alloc::NoLoss no_loss = ::foundation::alloc::NoLoss::starter_keeps_content;

    // The ends, and what the body of the mint gets after the channel.
    using lane_index = typename ring_type::lane_index;
    using lane_writer = typename ring_type::lane_writer;
    using lane_name = std::conditional_t<has_pool, lane_index, detail::merge::NoLaneName>;
    template <Generation How>
    using producer_of = std::conditional_t<ChannelBox<T>, MergeBoxProducer<MergeChannel, How, Brand>,
                                           MergeProducer<MergeChannel, How, Brand>>;
    using ProducerEnd = producer_of<Generation::first>;
    using ConsumerEnd = MergeConsumer<MergeChannel, Brand>;
    template <Generation How>
    using inner_pool = NoInnerPool;
    using PoolEnd = ProducerPool<MergeChannel, Generation::first>;
    using Producers = ::foundation::core::FixedList<ProducerEnd, static_cast<std::size_t>(Most)>;
    using Rights = detail::merge::RightsOf<has_pool, ConsumerEnd, Producers, PoolEnd>;

    // A channel of one empty lane for each producer.  Only the scope of the channel calls
    // it.  Complexity: one allocation, and linear in the cells.
    MergeChannel(detail::slot_scope::ScopeKey const& /*key*/, detail::merge::LanesOfMint<Most> const& lanes) noexcept
        requires(!has_pool)
        : ring_{lanes.alloc, lanes.count}, ends_{static_cast<std::uint64_t>(lanes.count.raw())} {}
    // A channel with a pool: its lanes, the first producers and the pool.
    MergeChannel(detail::slot_scope::ScopeKey const& /*key*/,
                 detail::merge::LateLanesOfMint<Most> const& lanes) noexcept
        requires has_pool
        : ring_{lanes.alloc, lanes.count.lanes()},
          ends_{static_cast<std::uint64_t>(lanes.count.first().raw()) + 1},
          lanes_in_use_{lanes.count} {}

    // A Record of the consumer, the producer of each lane in the order of the lanes, and the pool.
    // The scope calls it one time for a channel.  Complexity: linear in the lanes.
    [[nodiscard]] auto rights_of_each_slot(detail::slot_scope::ScopeKey const& key) noexcept {
        auto const wrap = [](std::uint32_t /*lane*/, ProducerEnd producer) noexcept { return producer; };
        if constexpr (has_pool) {
            return ::foundation::core::Record<ConsumerEnd, Producers, PoolEnd>{
                open_consumer(key), open_producers<Producers>(key, wrap), open_pool(key)};
        } else {
            return Rights{open_consumer(key), open_producers<Producers>(key, wrap)};
        }
    }

    // The parts of the ends, for a channel that holds this one.  Its scope calls each of
    // them one time.  wrap makes the element of List from a lane and its producer.
    [[nodiscard]] ConsumerEnd open_consumer(detail::slot_scope::ScopeKey const& /*key*/) noexcept {
        return ConsumerEnd{*this, ::foundation::BindingKey<MergeChannel>{}};
    }
    [[nodiscard]] PoolEnd open_pool(detail::slot_scope::ScopeKey const& /*key*/) noexcept
        requires has_pool
    {
        return PoolEnd{*this, ::foundation::BindingKey<MergeChannel>{}, NoInnerPool{}};
    }
    template <class List, class Wrap>
    [[nodiscard]] List open_producers(detail::slot_scope::ScopeKey const& /*key*/, Wrap const& wrap) noexcept {
        List producers{};
        // The pool of the mint stands in the count too.  No end closed yet, so the count is at most one
        // more than Most, and its low bits hold it.
        std::uint32_t const live = ::foundation::core::wrapping_narrow<std::uint32_t>(ends_->live_producers());
        std::uint32_t const count = has_pool ? live - 1 : live;
        for (std::uint32_t lane = 0; lane < count; ++lane) {
            ProducerEnd producer{*this, ::foundation::BindingKey<MergeChannel>{},
                                 ring_.open_next_lane(typename ring_type::ConsumerProof{}), name_of_(lane)};
            static_cast<void>(producers.append(::foundation::linear::call_lent(wrap, lane, std::move(producer)))
                                  .expect("the count of the producers is at most the bound of the list"));
        }
        return producers;
    }

    // The end of a producer, and the end of the consumer.  Each one is the last touch of
    // that end.
    template <Generation How>
    void end_producer(::foundation::algebra::grade_key<MergeProducer<MergeChannel, How, Brand>> const& /*key*/,
                      lane_name lane) noexcept {
        end_producer_(lane);
    }
    template <Generation How>
    void end_producer(::foundation::algebra::grade_key<MergeBoxProducer<MergeChannel, How, Brand>> const& /*key*/,
                      lane_name lane) noexcept {
        end_producer_(lane);
    }
    void end_consumer(::foundation::algebra::grade_key<ConsumerEnd> const& /*key*/) noexcept { ends_->end_consumer(); }

    // The doors of a pool (fixy/concurrent/ProducerPool.h).  The key says that a live pool calls
    // them, so the count of the ends is not zero.
    template <Generation How>
        requires has_pool
    [[nodiscard]] ProducerPool<MergeChannel, next_generation(How)>
    split_pool(::foundation::algebra::grade_key<ProducerPool<MergeChannel, How>> const& /*key*/,
               NoInnerPool& /*inner*/) noexcept {
        ends_->add_producer();
        return {*this, ::foundation::BindingKey<MergeChannel>{}, NoInnerPool{}};
    }
    template <Generation How>
        requires has_pool
    [[nodiscard]] ::foundation::core::Option<producer_of<next_generation(How)>>
    open_late(::foundation::algebra::grade_key<ProducerPool<MergeChannel, How>> const& /*key*/, NoInnerPool& /*inner*/,
              nondet_ /*nondet*/) noexcept {
        using Joined = producer_of<next_generation(How)>;
        CRUCIBLE_TRY(lane, lanes_in_use_.take_first_free());
        ends_->add_producer();
        return ::foundation::core::Option<Joined>::some(
            Joined{*this, ::foundation::BindingKey<MergeChannel>{},
                   ring_.open_lane(typename ring_type::ConsumerProof{}, lane), lane});
    }
    template <Generation How>
        requires has_pool
    [[nodiscard]] bool
    is_only_end(::foundation::algebra::grade_key<ProducerPool<MergeChannel, How>> const& /*key*/) const noexcept {
        return ends_->live_producers() == 1;
    }
    // A producer holds its lane from its open to its close, and a pool holds none.
    template <Generation How>
        requires has_pool
    [[nodiscard]] std::size_t
    count_live_producers(::foundation::algebra::grade_key<ProducerPool<MergeChannel, How>> const& /*key*/,
                         NoInnerPool const& /*inner*/, nondet_ /*nondet*/) const noexcept {
        return lanes_in_use_.count_held(ring_.count_minted_lanes());
    }
    template <Generation How>
        requires has_pool
    void end_pool(::foundation::algebra::grade_key<ProducerPool<MergeChannel, How>> const& /*key*/,
                  NoInnerPool&& /*inner*/) noexcept {
        ends_->end_producer();
    }

    // The cell of the Box of a push, and the Box of a cell that a full lane did not copy.
    template <Generation How>
        requires ChannelBox<T>
    [[nodiscard, gnu::always_inline]] static cell_type
    seal(::foundation::algebra::grade_key<MergeBoxProducer<MergeChannel, How, Brand>> const& /*key*/,
         T&& box) noexcept {
        ::foundation::core::box_word_key<MergeChannel> const word_key{};
        return std::move(box).release_to_word(word_key).seal(word_key);
    }
    template <Generation How>
        requires ChannelBox<T>
    [[nodiscard, gnu::always_inline]] static T
    take_back(::foundation::algebra::grade_key<MergeBoxProducer<MergeChannel, How, Brand>> const& /*key*/,
              cell_type&& cell) noexcept {
        return open_(std::move(cell));
    }

    // The receives of the one consumer.
    [[nodiscard, gnu::always_inline]] ::foundation::core::Option<T>
    try_pop(::foundation::algebra::grade_key<ConsumerEnd> const& /*key*/, nondet_ nondet) noexcept {
        return pop_(nondet);
    }
    [[nodiscard, gnu::always_inline]] Received<T>
    try_receive(::foundation::algebra::grade_key<ConsumerEnd> const& /*key*/, nondet_ nondet) noexcept {
        return detail::merge::receive_from_<T>(
            [this, nondet] [[gnu::always_inline]] () noexcept { return pop_(nondet); },
            [this] [[gnu::always_inline]] () noexcept { return has_ended(); });
    }
    // The loop of a receive decides the end here too, so the read of the end comes before the walk
    // that finds no item.
    [[nodiscard]] Received<ItemWaits> look(::foundation::algebra::grade_key<ConsumerEnd> const& /*key*/,
                                           nondet_ nondet) noexcept {
        return detail::merge::receive_from_<ItemWaits>(
            [this, nondet]() noexcept -> ::foundation::core::Option<ItemWaits> {
                if (!ring_.find_item(typename ring_type::ConsumerProof{}, nondet)) return ::foundation::core::none;
                return ::foundation::core::some(ItemWaits{});
            },
            [this]() noexcept { return has_ended(); });
    }
    template <class Freed>
    [[nodiscard, gnu::always_inline]] Received<T>
    try_receive_freeing(::foundation::algebra::grade_key<ConsumerEnd> const& /*key*/, nondet_ nondet,
                        Freed& freed) noexcept {
        return detail::merge::receive_from_<T>(
            [this, nondet, &freed] [[gnu::always_inline]] () noexcept {
                return item_of_(ring_.try_pop_freeing(typename ring_type::ConsumerProof{}, nondet, freed));
            },
            [this] [[gnu::always_inline]] () noexcept { return has_ended(); });
    }

    // Gives each Box that is left in a lane to on_rest (the channel of Boxes).  Only the scope
    // calls it, one time, after the body.  An end that did not close ends the process, because
    // its thread could still take a Box.  Complexity: linear in the Boxes and in the lanes.
    template <class OnRest>
        requires ChannelBox<T>
    void give_rest(detail::slot_scope::ScopeKey const& /*key*/, nondet_ nondet, OnRest& on_rest) noexcept {
        CRUCIBLE_FATAL_INVARIANT(has_ended());
        CRUCIBLE_FATAL_INVARIANT(has_consumer_ended());
        bool is_popped = true;
        while (is_popped) {
            is_popped = pop_(nondet).match(
                [&on_rest](T box) noexcept {
                    ::foundation::linear::call_lent(static_cast<::foundation::core::repeat_body_t<OnRest, T>&>(on_rest),
                                                    std::move(box));
                    return true;
                },
                []() noexcept { return false; });
        }
    }

    template <class Body>
        requires ChannelValue<T> && detail::BatchBody<Body, T>
    [[nodiscard, gnu::always_inline]] Received<std::size_t>
    try_receive_batch(::foundation::algebra::grade_key<ConsumerEnd> const& /*key*/, nondet_ nondet,
                      Body&& body) noexcept {
        using Count = ::foundation::core::Option<std::size_t>;
        return detail::merge::receive_from_<std::size_t>(
            [this, nondet, &body] [[gnu::always_inline]] () noexcept {
                std::size_t const count = ring_.try_visit(typename ring_type::ConsumerProof{}, nondet, body);
                return count != 0 ? Count::some(count) : Count{::foundation::core::none};
            },
            [this] [[gnu::always_inline]] () noexcept { return has_ended(); });
    }

    // True when each producer ended.  Items can still wait in the lanes.
    [[nodiscard]] bool has_ended() const noexcept { return ends_->live_producers() == 0; }

    // True when the consumer closed.  A lane can still have room.
    [[nodiscard]] bool has_consumer_ended() const noexcept { return ends_->has_consumer_ended(); }

    // True when each producer and the consumer closed, so no end touches the channel again.
    [[nodiscard]] bool has_each_side_ended() const noexcept { return has_ended() && has_consumer_ended(); }

    // Snapshots of the lanes, for telemetry.  Complexity: linear in the lanes.
    [[nodiscard]] bool empty_approx(nondet_ nondet) const noexcept { return ring_.empty_approx(nondet); }
    [[nodiscard]] std::size_t size_approx(nondet_ nondet) const noexcept { return ring_.size_approx(nondet); }

private:
    // The Box of a cell that a pop took out of its lane, or that a full lane did not copy.
    [[nodiscard, gnu::always_inline]] static T open_(cell_type&& cell) noexcept
        requires ChannelBox<T>
    {
        ::foundation::core::box_word_key<MergeChannel> const word_key{};
        return ::foundation::core::claim_box(std::move(cell).open(word_key), word_key);
    }

    // The next item of the lanes, or no value when a walk finds none.  The ring gives each
    // cell to one pop, so the cell of a Box opens one time.
    [[nodiscard, gnu::always_inline]] ::foundation::core::Option<T> pop_(nondet_ nondet) noexcept {
        return item_of_(ring_.try_pop(typename ring_type::ConsumerProof{}, nondet));
    }
    [[nodiscard, gnu::always_inline]] static ::foundation::core::Option<T>
    item_of_(::foundation::core::Option<cell_type>&& popped) noexcept {
        if constexpr (ChannelBox<T>) {
            return std::move(popped).match(
                [](cell_type cell) noexcept { return ::foundation::core::Option<T>::some(open_(std::move(cell))); },
                []() noexcept { return ::foundation::core::Option<T>{::foundation::core::none}; });
        } else {
            return std::move(popped);
        }
    }

    // What a producer of a lane keeps of its lane.
    [[nodiscard]] static constexpr lane_name name_of_(std::uint32_t lane) noexcept {
        if constexpr (has_pool) {
            return lane_name{lane};
        } else {
            static_cast<void>(lane);
            return {};
        }
    }

    // The lane goes back before the step of the count, because that step is the last touch of a
    // producer.
    void end_producer_(lane_name lane) noexcept {
        if constexpr (has_pool) {
            lanes_in_use_.give_back(lane);
        } else {
            static_cast<void>(lane);
        }
        ends_->end_producer();
    }

    ring_type ring_;
    // The ends of the two sides, on a line of their own.
    ::foundation::core::CacheLine<detail::merge::EndsOfSides> ends_;
    [[no_unique_address]] lanes_in_use_type lanes_in_use_{};
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
};

// The shape of a merge channel: lanes of Cells items of T, and at most Most producers (the
// count of the producers).  T is a value or a Box (the channel of Boxes).
template <MergeItem T, LaneCells Cells, LaneCount Most>
    requires detail::slot_scope::SlotCount<static_cast<std::size_t>(Most)>
struct MergeOf final {
    using item_type = T;
    using producer_count = ProducerCount<Most>;
    using lanes_of_mint = detail::merge::LanesOfMint<Most>;
    template <::foundation::brand::IsBrand Brand>
    using channel = MergeChannel<T, Cells, Most, Brand>;

    // The parts of the same shape with a pool, which Late reads (fixy/concurrent/ProducerPool.h).
    using late_producer_count = JoinCount<Most>;
    using late_lanes_of_mint = detail::merge::LateLanesOfMint<Most>;
    template <::foundation::brand::IsBrand Brand>
    using late_channel = MergeChannel<T, Cells, Most, Brand, Joins::while_a_pool_lives>;
};

// A shape of a merge channel, and a body that fits the scope of its channel.
template <class Shape, class Body, class Brand>
concept MergeBody = detail::slot_scope::BodyLeavesScope<Body, typename Shape::template channel<Brand>>;

// Builds a merge channel of count producers, calls body(channel, consumer, producers) one
// time, and gives the value of the body, or Unit (the ends).  For a shape with a pool, the
// body also gets the pool, after the producers.  The pack Refused takes each
// explicit template argument after the shape and refuses it, so no caller names the brand
// of the scope.  Complexity: one allocation, and linear in the cells.
template <class Shape, class... Refused, class Body, ::foundation::brand::IsBrand Fresh = CRUCIBLE_SCOPE_BRAND>
    requires ::foundation::core::NamesNoArgument<Refused...> && ChannelValue<typename Shape::item_type>
          && MergeBody<Shape, Body, Fresh>
[[nodiscard]] CRUCIBLE_INLINE detail::slot_scope::scope_value_t<Body, typename Shape::template channel<Fresh>>
mint_merge(::foundation::effects::Alloc alloc, typename Shape::producer_count count, Body&& body) noexcept {
    return detail::slot_scope::ScopeDoor::run<typename Shape::template channel<Fresh>>(
        typename Shape::lanes_of_mint{alloc, count}, static_cast<Body&&>(body),
        [](auto const& channel, detail::slot_scope::ScopeKey const& /*key*/) noexcept {
            CRUCIBLE_FATAL_INVARIANT(channel.has_each_side_ended());
        });
}

// A body that does not fit the scope binds to this overload, so the refusal gives
// the reasons.
template <class Shape, class... Refused, class Body, ::foundation::brand::IsBrand Fresh = CRUCIBLE_SCOPE_BRAND>
    requires ::foundation::core::NamesNoArgument<Refused...> && ChannelValue<typename Shape::item_type>
              && (!MergeBody<Shape, Body, Fresh>)
void mint_merge(::foundation::effects::Alloc alloc, typename Shape::producer_count count,
                Body&& body) = delete("mint_merge: " CRUCIBLE_SLOT_SCOPE_BODY_REFUSAL);

// A callable that takes each Box that is left in a merge channel of Boxes (the channel of
// Boxes): it takes the Box by value or by &&, gives void and does not throw.  A callable that a
// const Box fits can only look at the Box, and the object would end after it with no word of the
// caller.  A callable that takes the Box by && and does not move it passes, because no type
// tells it from one that does.  The channel calls it one time for each Box, so it passes the
// gates of a body that a door calls many times (RepeatGates of foundation/core/DoorGates.h).
// It can move a Box into an object of its caller, because the object of a Box holds no borrow.
template <class OnRest, class Item>
concept RestTaker =
    ::foundation::linear::LentNothrowCall<OnRest&, Item> && !::foundation::linear::LentCall<OnRest&, Item const>
    && std::is_void_v<::foundation::linear::lent_result_t<OnRest&, Item>>
    && ::foundation::core::RepeatGates<OnRest, Item>;

// The same mint for a shape whose item is a Box.  After the body, on_rest gets each Box that
// nobody received (the channel of Boxes).
template <class Shape, class... Refused, class OnRest, class Body,
          ::foundation::brand::IsBrand Fresh = CRUCIBLE_SCOPE_BRAND>
    requires ::foundation::core::NamesNoArgument<Refused...> && ChannelBox<typename Shape::item_type>
          && RestTaker<OnRest, typename Shape::item_type> && MergeBody<Shape, Body, Fresh>
[[nodiscard]] CRUCIBLE_INLINE detail::slot_scope::scope_value_t<Body, typename Shape::template channel<Fresh>>
mint_merge(::foundation::effects::Alloc alloc, ::foundation::effects::cap::Nondet nondet,
           typename Shape::producer_count count, OnRest&& on_rest, Body&& body) noexcept {
    return detail::slot_scope::ScopeDoor::run<typename Shape::template channel<Fresh>>(
        typename Shape::lanes_of_mint{alloc, count}, static_cast<Body&&>(body),
        [nondet, &on_rest](auto& channel, detail::slot_scope::ScopeKey const& key) noexcept {
            channel.give_rest(key, nondet, on_rest);
        });
}

// A mint of a shape of Boxes with no on_rest, and one whose on_rest or body does not fit, bind
// to these two overloads, so the refusal gives the reasons.
template <class Shape, class... Refused, class Body>
    requires ::foundation::core::NamesNoArgument<Refused...> && ChannelBox<typename Shape::item_type>
void mint_merge(::foundation::effects::Alloc alloc, typename Shape::producer_count count, Body&& body) =
    delete("mint_merge: a consumer can close before it receives each Box, so a channel of Boxes asks what happens to "
           "a Box that is left.  Call mint_merge<Shape>(alloc, nondet, count, on_rest, body), where on_rest takes the "
           "Box");
template <class Shape, class... Refused, class OnRest, class Body,
          ::foundation::brand::IsBrand Fresh = CRUCIBLE_SCOPE_BRAND>
    requires ::foundation::core::NamesNoArgument<Refused...> && ChannelBox<typename Shape::item_type>
              && (!RestTaker<OnRest, typename Shape::item_type> || !MergeBody<Shape, Body, Fresh>)
void mint_merge(::foundation::effects::Alloc alloc, ::foundation::effects::cap::Nondet nondet,
                typename Shape::producer_count count, OnRest&& on_rest, Body&& body) =
    delete("mint_merge: on_rest takes a Box by value or by &&, gives void, is noexcept and holds no linear value, "
           "and no capture of it can store a borrow outside the call or for its next call, "
           "or " CRUCIBLE_SLOT_SCOPE_BODY_REFUSAL);

}  // namespace fixy::concurrent
