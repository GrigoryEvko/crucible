#pragma once

// A channel over a ring behind linear permissions.  The handle types carry
// the role, so a push from the consumer side or a pop from the producer side
// does not compile.  The form of the channel (ChannelForm) chooses the ring
// and the producer side.  The consumer handle, the tags, the splits and the
// end of the stream are written one time for each form.
//
// Forms
//     wire    One linear producer token and one linear consumer token, over
//             the ring of fixy/concurrent/WireRing.h.  Give the tag the
//             annotation item_stream when the consumer only takes the items
//             and nobody waits for an answer.  Small items then take the ring
//             over lines, which has the higher rate.  In the net of a program
//             the channel is a plain wire.  The producer handle is linear
//             (foundation/Linear.h), and its doors are release(), which gives
//             the token back, and close(), which ends the stream.
//     merge   Producer shares that a pool lends, each with one lane that the
//             handle claims, and one linear consumer token, over the merge
//             ring of fixy/concurrent/MergeRing.h.  In the net of a program
//             the channel is a merge agent: the schedule decides the order of
//             the items of many producers, so each pop takes the bare tag of
//             Nondet.  The producer side is fractional because the ring has
//             many producers and its membership changes.  A linear producer
//             token would force a handoff between producer threads or a split
//             into a fixed number of slots.  The pool parks the producer token
//             of the split root, and each producer handle holds one share of
//             it and the lease of one lane.  The count of the lanes is the
//             sixth parameter, the bound of the live producer handles, and
//             Capacity is the capacity of each lane.  A push is the push of
//             one SPSC ring, so no two producers write one line.
//             A producer that opens after the last one ended can lose its items.
//             So a merge of values or of Boxes takes mint_merge of
//             fixy/concurrent/MergeChannel.h, and no channel of the base holds
//             this form inside.
//     lanes   Producer shares that a pool lends, each with one lane of the
//             ring of lanes of fixy/concurrent/LaneRing.h, and one linear
//             consumer token.  The consumer reads the lanes in one fixed
//             order (the order of that header): the items of a lane in the
//             order of their pushes, and one item of each lane in turn, in
//             the order of the lane indexes.  So the merged stream is a
//             function of the items of each lane, and a pop takes no tag of
//             Nondet.  In the net of a program the channel is a fixed join of
//             its lanes, and not a merge agent.  The count of the lanes is
//             the sixth parameter, and Capacity is the capacity of each lane.
//             The lane of each producer handle is an input of the program,
//             and not a result of the schedule.  Each lane has one linear
//             token (the lane tokens below), so each lane has one live
//             producer.  The consumer waits for the lane of its turn (the
//             stall of LaneRing.h), so each lane needs a producer that ends
//             it.
//     pool    Producer shares and consumer shares that two pools lend, over
//             the MPMC ring of fixy/concurrent/MpmcRing.h.  It is the
//             injector and the work queue of a pool of workers.  In the net
//             of a program the channel is a merge agent on each side: the
//             schedule decides the order of the items of many producers and
//             which consumer reads which item, so each pop takes the bare tag
//             of Nondet.  The pool of the consumer side parks the consumer
//             token of the split root, and each consumer handle holds one
//             share of it.
//     In each form but the pool the consumer side is linear, because the pop
//     of each such ring assumes one consumer: the tail has one writer and no
//     synchronization.  The ring of the pool claims each pop with a swap on
//     its tail, so its consumer side is fractional.
//
// Brand
//     A channel has the brand of the root that its permissions grow from.
//     The caller mints the whole root, names its brand in the channel type,
//     and splits the root into the producer token and the consumer token.  A
//     root of another call site has another brand, so its tokens open no
//     endpoint of this channel, and two channels of two root sites are two
//     types, which a pipeline does not join.  The tags hold the form, so a
//     root of one form opens no channel of the other form, and channel_t
//     names the channel of a root type.
//
//     One call site that runs two times mints two roots of one brand, and no
//     type tells them apart.  The run-time floor there is a claim on each
//     linear role (foundation/ChannelBinding.h): a second live handle of one
//     role ends the process, and a handle takes the role again after the last
//     one ended.
//
// End of the stream
//     The end of the last live producer handle with its token closes the
//     channel, and try_receive of the consumer then gives StreamEnded after
//     the last item (fixy/concurrent/ChannelEnd.h).  A release does not close
//     the channel, and the next producer handle opens it again.  A channel of
//     lanes closes when each lane ended: the end of a producer handle ends
//     its lane (the end of a lane of fixy/concurrent/LaneRing.h).
//
// Place of a push and of a pop
//     A push, a pop and a receive of one item are always inline.  Each one is
//     about twenty instructions, and the reload of a full or a closed ring
//     stands in a cold function.  So the call costs the same in a small and in
//     a large caller.  A batch has no such mark: its copy of a run is large
//     next to a call, and one call moves many items.
//
// Batches
//     The ends of a wire and of a merge push and receive many items in one
//     call, with the proofs of the calls of one item.  The items keep the
//     order of a row of such calls, so a program can mix the two.
//
//     try_push_batch pushes the first items of a View that the free cells
//     hold, and it drops them from the View of the caller, so the rest goes
//     into the next call.  A push publishes the head of its ring one time, and
//     the consumer reads that line.  So a push of whole cache lines of items,
//     such as 64 items of 8 bytes, moves fewer lines for each item.
//
//     try_receive_batch lends the next items to a body, in their cells and with
//     no copy.  It gives the count of the items, at least one, or the answer
//     of try_receive: RingEmpty, or StreamEnded after the last item.  It
//     is the first choice of a consumer that reads its items and drops them.  A
//     consumer that must keep the items copies them in its body.
//       - Each call of the body gets one View of consecutive items, at least
//         one.  A receive makes one or more calls of the body, in the order of
//         the items.  The count of the calls and the length of a View follow
//         the layout of the cells, so a body relies on neither of them.
//       - A receive lends items of one lane of a merge, and in all at most
//         visit_bound of its ring, a quarter of the cells and at most 256.
//         It can stop at the end of the cells, and the next receive then gives
//         the rest.
//       - A wire that carries a stream of small items gives one View for each
//         line of its ring, so a View has at most 7 items of 8 bytes.
//       - The producer sees the cells of a View as free only after the body
//         returned.  So the producer of a full ring waits at most for the
//         bodies of one receive.
//       - A producer can push and close while the body runs.  The next calls give
//         each of those items, and then the end.
//       - The body keeps no borrow of the View.  It reaches no writer of the
//         ring, no consumer end and no erased object, such as a pointer to void
//         (SpscRunBody of fixy/concurrent/SpscRing.h and HoldsNoLinearValue of
//         foundation/Linear.h).  A channel lends no
//         value that holds an address, such as the word of a Box
//         (RingLendValue of foundation/core/RingCells.h).  A pop gives it.
//
// Lane tokens
//     A lanes channel holds one linear token for each lane of a stream
//     (LaneToken).  A token holds the channel and the proof of its lane, so
//     it opens a producer of that lane of that channel only: the producer
//     door takes the token and no channel.  Two channels of one type have
//     tokens of one type, and the token of a lane of one of them opens no
//     producer of the other.  mint_lanes_channel builds the channel and the
//     first set of its tokens, one for each lane.  The producer door takes a
//     token by move, and the end of its handle ends the lane and the token.
//     So a lane ends one time in a stream, and no token of an ended lane
//     lives.  A token that ends with no producer ends its lane, so a dropped
//     token leaves no lane open.  A refused lend gives the token back.  The
//     drain of the channel
//     gives a new set when each lane ended, and no set while a lane is open:
//     the stream then goes on, and each open lane keeps its token.  The drain
//     knows that each lane ended from the end word of each lane, the read
//     that try_receive gives StreamEnded from.  A move of a token empties
//     the source, and the producer door ends the process on an empty token:
//     the rule use-after-move does not see a move through a callee that takes
//     the token by lvalue reference.  A merge form of a later door, which
//     takes a set of lanes, is a second source of the same token.
//
// Frame doors
//     A frame door opens the end of one role, gives its body a handle of that
//     end by value, and gives the result of the body.  The handle type takes
//     the scope brand of the call (CRUCIBLE_SCOPE_BRAND of foundation/
//     Brand.h), so no code outside the body can spell it.  The rule
//     brand-escape of the quarantine plugin refuses an object of static or
//     thread storage duration that holds the brand, and the gate of each door
//     refuses at the type a result that holds it (FrameResult of
//     foundation/core/Choice.h).  So a handle does not outlive the frame of
//     its door, and each handle ends before its channel.  That gate is a
//     constraint of each door, with no deleted twin: each candidate of a
//     call takes a scope brand of its own, so a twin would compile the body
//     again on a second handle type, and nested frames would double that at
//     each level.  The doors:
//         with_producer(channel, token, body)          a wire
//         with_producer(channel, nondet, body)         a merge
//         with_producer(nondet, lane token, body)      a lanes channel
//         with_consumer(channel, token, body)          each form
//         with_ends(channel, producer token, consumer token, body)
//                                                      a wire
//     A door of a pooled form gives an Option of the result of the body (Unit
//     for a body that gives void), and no value while the producer root is
//     out of the pool.
//
//     A door runs its body one time, so it owns the body and calls it through
//     the once door call_once of foundation/Linear.h, and a named body meets
//     a deleted twin with its reason.  A body can then hold a linear value by
//     value, and the rule must-consume reads each consume of it.  The doors
//     take this form and not the gate HoldsNoLinearValue of a borrowed body:
//     nested frames, such as the four frames of the pipeline of
//     src/BackgroundThread.cpp, give an inner body the handles of the outer
//     frames, and the inner body consumes them.  A capture by reference of a
//     linear value hides that consume from each rule, so an inner body takes
//     the outer handles by move.  The doors serve each channel family that names its
//     ends, its tags and its form in the shape of this header:
//     fixy/concurrent/PermissionedBoxChannel.h and crucible/
//     PermissionedMetaLog.h.
//
//     The ends of the roles (ProducerEnd and ConsumerEnd) are nested classes,
//     so the check of synchronized{} of foundation/Transfer.h reads their
//     doors.  A handle (ProducerHandle, ConsumerHandle) derives from its end
//     privately and shows the doors of the end, so no code outside it binds
//     a reference to the end.  The type of an end stays spellable, but no
//     code outside the frame doors gets a value of it: each constructor of an
//     end is private, and each claim door that makes an end takes a
//     ChannelFrameKey, whose only friends are the frame doors.  The doors are
//     free functions and no members, because the door check cannot read a
//     member template with a pack before a defaulted brand.
//
// Owner of the channel
//     A side touches the channel after it stored its end: the end of a wire
//     gives its role back, and a parked end notifies the other side.  A side
//     that is awake can see that end first.  So the owner of a channel stands
//     outside both sides, and it ends the channel after both came back
//     (test/model/test_model_channel_owner.cpp).  Three gates ask the types for
//     that:
//       - A thread door that takes a handle, the token of a lane or a
//         reference to the channel joins before it returns.  The one door that
//         does not, mint_owned_thread, refuses each of them.
//       - A frame door refuses a body that reaches an owner of a channel of
//         this class, such as a Box (ReachesNoOwnerOf of
//         foundation/core/ChannelOwner.h).  The body captures the channel by
//         reference in place of its owner.
//       - A thread door that runs more than one body refuses a body that can end a
//         channel that another body of the call names (EndNoChannelOfAnother
//         there).  So the program keeps the Box in the frame around both threads.
//     The gates read the captures of the bodies, and that header states the
//     owners that they do not see.

#include <fixy/concurrent/ChannelEnd.h>
#include <fixy/concurrent/EventCount.h>
#include <fixy/concurrent/HandleTraits.h>
#include <fixy/concurrent/LaneRing.h>
#include <fixy/concurrent/MergeRing.h>
#include <fixy/concurrent/MpmcRing.h>
#include <fixy/concurrent/SpscRing.h>
#include <fixy/concurrent/WireRing.h>
#include <fixy/concurrent/WorkingSet.h>

#include <foundation/Brand.h>
#include <foundation/ByteSeal.h>
#include <foundation/ChannelBinding.h>
#include <foundation/Linear.h>
#include <foundation/Pinned.h>
#include <foundation/Platform.h>
#include <foundation/Transfer.h>
#include <foundation/alloc/PlaceFacts.h>
#include <foundation/core/ChannelOwner.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Compare.h>
#include <foundation/core/DoorGates.h>
#include <foundation/core/Frame.h>
#include <foundation/core/Ref.h>
#include <foundation/core/Region.h>
#include <foundation/core/RingCells.h>
#include <foundation/core/ScopeMint.h>
#include <foundation/effects/Effect.h>
#include <foundation/permissions/Permission.h>
#include <foundation/permissions/SharedPermission.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <utility>

// The claims the carriers in this header make that no lattice grades.
// foundation/diag/RowHash.h folds each identity, so every carrier here takes
// a cache slot of its own rather than the zero a bare payload has.  The spsc
// structs are the claims of the wire form, the mpsc structs are the claims
// of the merge form, the lanes structs are the claims of the lanes form, and
// the mpmc structs are the claims of the pool form.
namespace fixy::row_discipline {
struct spsc_channel;
struct spsc_producer;
struct spsc_consumer;
struct mpsc_channel;
struct mpsc_producer;
struct mpsc_consumer;
struct lanes_channel;
struct lanes_producer;
struct lanes_consumer;
struct mpmc_channel;
struct mpmc_producer;
struct mpmc_consumer;
}  // namespace fixy::row_discipline

namespace fixy::concurrent {

// The form of a permissioned channel (the forms).  A planned form, such as
// a broadcast channel, adds a value here and a specialization of
// detail::channel_form_parts, which holds each body that reads the form.  The
// channel states the producer door of each form and the doors that one form
// alone has, such as the release of a wire, so a planned form with a door of
// its own adds that door too.
enum class ChannelForm : std::uint8_t {
    wire = 0,
    merge = 1,
    lanes = 2,
    pool = 3,
};

// The triple states its split in its own members: the whole names the
// producer and the consumer, and each of the two names the whole (the split
// statement of foundation/permissions/Permission.h).  So a user tag takes no
// per-tag boilerplate.
//
// A ring is memory the process already owns, so a touch of it through either
// endpoint incurs no effect: the three tags declare the empty row.  They are
// templates, so the row is a member rather than an edge.
namespace channel_tag {

template <ChannelForm Form, typename UserTag>
struct Producer;
template <ChannelForm Form, typename UserTag>
struct Consumer;

template <ChannelForm Form, typename UserTag>
struct Whole {
    using permission_row = ::foundation::effects::Row<>;
    using permission_split = ::foundation::permissions::split_into<Producer<Form, UserTag>, Consumer<Form, UserTag>>;
};
template <ChannelForm Form, typename UserTag>
struct Producer {
    using permission_row = ::foundation::effects::Row<>;
    using permission_parent = Whole<Form, UserTag>;
};
template <ChannelForm Form, typename UserTag>
struct Consumer {
    using permission_row = ::foundation::effects::Row<>;
    using permission_parent = Whole<Form, UserTag>;
};

}  // namespace channel_tag

namespace detail {

// The pool of a wire channel: none.  The claim of the producer role is the
// whole producer side of a wire.
struct no_producer_pool {};

// The lane of a producer handle, for a form with no lanes: none.  The handle
// of each such form builds it from the first index.
struct no_lane {
    constexpr explicit no_lane(::foundation::core::StaticIndex<0> /*first*/) noexcept {}
};

// The position of a consumer handle of a form whose ring keeps it: none.  The
// consumer of a merge and of the lanes form walks the lanes, so each lane keeps
// the position of the consumer beside it, and a consumer of a pool claims each
// pop on the tail of its ring.  Each body of such a form takes the position, as
// the bodies of a wire do, and reads nothing of it.
struct no_consumer_position {};

// The proof of a push of a form whose ring needs none from the channel: the
// merge ring pushes through the lease of the lane of the producer handle, and
// the ring of lanes takes the proof of the lane that the producer handle
// holds.
struct no_producer_proof {};

// The batch receive of a form whose roster tells the end of its stream (the
// batches).  visit lends the next items of the ring to the body of the caller,
// and it gives their count.  A count of zero says that the ring held no item.
// The read of the closed state of the roster is an acquire, and it comes after
// such a visit.  So the visit after it finds each item that the stream still
// holds, and StreamEnded comes only after the last item.
//
// The two visits are the turns of one loop, because each visit is the whole body
// of the caller in place: two calls of visit would put that body there two times.
// The roster is a parameter of the template, so the check file of this header
// drives the loop at compile time with a script of its answers.
template <class Roster, class Visit>
    requires ::foundation::linear::HoldsNoLinearValue<Visit>
[[nodiscard, gnu::always_inline]] constexpr Received<std::size_t> receive_batch_from_(Roster const& roster,
                                                                                      Visit const& visit) noexcept {
    bool has_seen_close = false;
    for (;;) {
        std::size_t const count = ::foundation::linear::call_lent(visit);
        if (count != 0) [[likely]] {
            return Received<std::size_t>{count};
        }
        if (has_seen_close) return Received<std::size_t>{StreamEnded{}};
        if (!roster.is_closed()) [[likely]] {
            return Received<std::size_t>{RingEmpty{}};
        }
        has_seen_close = true;
    }
}

// What a form chooses: the ring, the share that a producer handle holds, the
// pool of the producer side, the lane of a producer handle, the row
// disciplines, the cache lines of one call of each handle, the texts of the
// claims, and each body that reads the form: the push, the pop, the receive,
// the batch push and the batch receive of a wire and of a merge, the end of a
// producer, the end of the stream, the drain and the end of a share.  Owner is
// the channel.  The ring of a wire names it, so only the channel makes the
// proofs of the two sides of that ring.  The ring of lanes names it, so only
// the channel reads the end of a lane.  Each body takes the members that it
// touches and the proofs that the channel mints, so the parts name no friend.
template <ChannelForm Form, RingValue T, std::size_t Capacity, LaneCount Lanes, typename ProducerTag, typename Brand,
          typename Owner>
struct channel_form_parts;

template <RingValue T, std::size_t Capacity, typename UserTag, typename Brand, typename Owner>
struct channel_form_parts<ChannelForm::wire, T, Capacity, LaneCount{1},
                          channel_tag::Producer<ChannelForm::wire, UserTag>, Brand, Owner> {
    using ProducerTag = channel_tag::Producer<ChannelForm::wire, UserTag>;
    // The traffic that the tag states, the size of the item and the capacity pick the layout
    // of the ring (fixy/concurrent/WireRing.h).
    using ring_type = WireRing<T, Capacity, Owner, traffic_of<UserTag>>;
    // The producer handle holds the linear token, and the claim of the
    // producer role keeps one live producer handle.
    using producer_share = ::foundation::permissions::Permission<ProducerTag, Brand>;
    using producer_pool = no_producer_pool;
    // The position of the producer lives in its end (the positions of
    // fixy/concurrent/SpscRing.h and of fixy/concurrent/StreamRing.h).
    using lane = typename ring_type::ProducerPosition;
    using lane_proof = no_lane;
    using consumer_position = typename ring_type::ConsumerPosition;
    // The proofs of the one producer and the one consumer of the ring.  The
    // channel mints each for one call, because a proof does not copy or move.
    using producer_proof = typename ring_type::producer_proof;
    using consumer_proof = typename ring_type::consumer_proof;
    using channel_discipline = ::fixy::row_discipline::spsc_channel;
    using producer_discipline = ::fixy::row_discipline::spsc_producer;
    using consumer_discipline = ::fixy::row_discipline::spsc_consumer;
    // A push reads the position in its handle and writes the head.  A pop reads
    // the position in its handle, writes the tail, and reads the roster of the
    // producers, which try_receive reads when the ring is empty.  Each side reads
    // the index of the other side only when its cache says that the ring is full
    // or empty.
    static constexpr std::size_t producer_lines = 2;
    static constexpr std::size_t consumer_lines = 3;

    // The texts of a claim of a role that a live handle holds.
    static constexpr ::foundation::core::TextView drain_producer_text{
        "a drain of a wire channel while its producer handle lives."};
    static constexpr ::foundation::core::TextView drain_consumer_text{
        "a drain of a wire channel while its consumer handle lives."};
    static constexpr ::foundation::core::TextView access_text{
        "recombined access to a wire channel while its producer handle lives."};

    // The position of a producer end and of a consumer end that open.
    [[nodiscard]] static lane open_producer(ring_type& ring, producer_proof const& proof) noexcept {
        return ring.open_producer(proof);
    }
    [[nodiscard]] static consumer_position open_consumer(ring_type const& ring, consumer_proof const& proof) noexcept {
        return ring.open_consumer(proof);
    }

    // The end of the position of a consumer end, before the end gives its role
    // back.  The ring then shows each pop of the position, so the next consumer
    // starts after them.
    [[gnu::always_inline]] static void end_consumer(ring_type& ring, consumer_proof const& proof,
                                                    consumer_position&& own) noexcept {
        ring.end_consumer_proven(proof, std::move(own));
    }

    // The push of the one producer of the ring, with its proof.
    [[nodiscard, gnu::always_inline]] static bool push(ring_type& ring, producer_proof const& proof, lane& own,
                                                       T const& item) noexcept {
        return ring.try_push_proven(proof, own, item);
    }

    // The pop of the one consumer of the ring, with its proof.
    [[nodiscard, gnu::always_inline]] static ::foundation::core::Option<T>
    pop(ring_type& ring, consumer_proof const& proof, consumer_position& own) noexcept {
        return ring.try_pop_proven(proof, own);
    }

    // The oldest item, RingEmpty, or StreamEnded after the last item.
    // The read of the closed state of the roster is an acquire, so the pop
    // after it finds each item that the stream still holds, and StreamEnded
    // comes only after the last item.
    [[nodiscard, gnu::always_inline]] static Received<T> receive(ring_type& ring, ProducerRoster const& roster,
                                                                 consumer_proof const& proof,
                                                                 consumer_position& own) noexcept {
        ::foundation::core::Option<T> item = ring.try_pop_proven(proof, own);
        if (item.is_some()) [[likely]] {
            return received_or<RingEmpty>(std::move(item));
        }
        if (!roster.is_closed()) [[likely]] {
            return Received<T>{RingEmpty{}};
        }
        return receive_after_close(ring, proof, own);
    }

    // A stream ends one time, so the pop after its end is cold.
    [[nodiscard]] CRUCIBLE_COLD static Received<T> receive_after_close(ring_type& ring, consumer_proof const& proof,
                                                                       consumer_position& own) noexcept {
        return received_or<StreamEnded>(ring.try_pop_proven(proof, own));
    }

    // The batch push of the one producer of the ring: the first items of rest
    // that the free cells hold, which it drops from rest (the batches).
    // Complexity: linear in the pushed items.
    [[nodiscard, gnu::always_inline]] static std::size_t push_batch(ring_type& ring, producer_proof const& proof,
                                                                    lane& own,
                                                                    ::foundation::core::View<T const>& rest) noexcept {
        std::size_t const count = ring.try_push_batch_proven(proof, own, rest);
        rest = rest.suffix_after(count);
        return count;
    }

    // The batch receive of the one consumer of the ring (the batches): a visit
    // in place, and the publish of the tail after the body returned.
    // Complexity: the cost of body.
    template <class Body>
        requires SpscRunBody<Body, T, ring_type, consumer_position>
    [[nodiscard, gnu::always_inline]] static Received<std::size_t>
    receive_batch(ring_type& ring, ProducerRoster const& roster, consumer_proof const& proof, consumer_position& own,
                  Body&& body) noexcept {
        return receive_batch_from_(roster,
                                   [&ring, &proof, &own, &body] [[gnu::always_inline]] () noexcept -> std::size_t {
                                       return ring.try_visit_proven(proof, own, body);
                                   });
    }

    // The end of the one producer of the stream, which closes it.
    CRUCIBLE_COLD static void end_producer(ring_type& /*ring*/, ProducerRoster& roster, lane&& /*lane*/) noexcept {
        roster.end_producer();
    }

    // True when the last producer handle ended and no handle opened the
    // channel after it.
    [[nodiscard]] static bool is_closed(ring_type const& /*ring*/, ProducerRoster const& roster) noexcept {
        return roster.is_closed();
    }

    // Gives each item of the ring to drop, the oldest first: each popped item
    // goes to drop, and the first empty pop ends the drain.  The caller holds
    // the claim of each role, so the drain pops with the proof of the one
    // consumer.  Complexity: linear in the count of the items.
    template <class Drop>
        requires ::foundation::linear::HoldsNoLinearValue<Drop>
    static void drain(ring_type& ring, consumer_proof const& proof, Drop&& drop) noexcept {
        consumer_position own = ring.open_consumer(proof);
        bool is_popped = true;
        while (is_popped) {
            is_popped = ring.try_pop_proven(proof, own)
                            .match(
                                [&drop](T item) noexcept {
                                    ::foundation::linear::call_lent(drop, std::move(item));
                                    return true;
                                },
                                [] noexcept { return false; });
        }
        ring.end_consumer_proven(proof, std::move(own));
    }

    // The end of the token of a producer handle: the linear token ends here.
    static void end_share(producer_share&& share) noexcept { ::foundation::linear::drop(std::move(share)); }
};

template <RingValue T, std::size_t Capacity, LaneCount Lanes, typename ProducerTag, typename Brand, typename Owner>
struct channel_form_parts<ChannelForm::merge, T, Capacity, Lanes, ProducerTag, Brand, Owner> {
    using ring_type = MergeRing<T, LaneCells{Capacity}, Lanes, Owner>;
    // The producer handle holds one share of the pool, which parks the
    // producer token, and the lease of the lane that it claimed (the lanes of
    // fixy/concurrent/MergeRing.h).
    using producer_share = ::foundation::permissions::SharedPermissionGuard<ProducerTag, Brand>;
    using producer_pool = ::foundation::permissions::SharedPermissionPool<ProducerTag, Brand>;
    using lane = typename ring_type::LaneLease;
    using lane_proof = no_lane;
    // A push goes through the lease of its lane, and the pop takes the proof
    // of the one consumer, which the channel mints for one call.
    using producer_proof = no_producer_proof;
    using consumer_proof = typename ring_type::ConsumerProof;
    using consumer_position = no_consumer_position;
    using channel_discipline = ::fixy::row_discipline::mpsc_channel;
    using producer_discipline = ::fixy::row_discipline::mpsc_producer;
    using consumer_discipline = ::fixy::row_discipline::mpsc_consumer;
    // A push reads the position in its lease and writes the head of its lane.  A
    // pop reads the cursor, the position of the consumer beside the lane of the
    // cursor and the tail of that lane, and the roster when a walk finds no
    // item.
    static constexpr std::size_t producer_lines = 2;
    static constexpr std::size_t consumer_lines = 4;

    // The texts of a claim that a live handle or a holder of the producer
    // root holds.
    static constexpr ::foundation::core::TextView drain_producer_text{
        "a drain of a merge channel while a recombined access or a deposit runs."};
    static constexpr ::foundation::core::TextView drain_consumer_text{
        "a drain of a merge channel while its consumer handle lives."};
    static constexpr ::foundation::core::TextView access_text{
        "recombined access to a merge channel while a drain or a deposit of its producer root runs."};
    static constexpr ::foundation::core::TextView deposit_text{
        "a deposit of the producer root of a merge channel while a recombined access or a drain runs."};

    // The ring keeps the position of its consumer.
    [[nodiscard]] static consumer_position open_consumer(ring_type const& /*ring*/,
                                                         consumer_proof const& /*proof*/) noexcept {
        return {};
    }
    static void end_consumer(ring_type& /*ring*/, consumer_proof const& /*proof*/,
                             consumer_position&& /*own*/) noexcept {}

    // The push of one of the producers: the push of the SPSC ring of the lane
    // of its lease.
    [[nodiscard, gnu::always_inline]] static bool push(ring_type& /*ring*/, producer_proof const& /*proof*/,
                                                       lane& lease, T const& item) noexcept {
        return lease.try_push(item);
    }

    // The pop of the one consumer.  The order of the items of many producers
    // reads the schedule, so the pop takes the tag of Nondet.
    [[nodiscard, gnu::always_inline]] static ::foundation::core::Option<T>
    pop(ring_type& ring, consumer_proof const& proof, consumer_position& /*own*/,
        ::foundation::effects::cap::Nondet nondet) noexcept {
        return ring.try_pop(proof, nondet);
    }

    // The next item, RingEmpty, or StreamEnded after the last item.  A
    // producer publishes the head of its lane with release order before its
    // handle ends, and the read of the closed state of the roster is an
    // acquire.  So the walk after that read finds each item of each lane, and
    // StreamEnded comes only after the last item.
    [[nodiscard, gnu::always_inline]] static Received<T> receive(ring_type& ring, ProducerRoster const& roster,
                                                                 consumer_proof const& proof,
                                                                 consumer_position& /*own*/,
                                                                 ::foundation::effects::cap::Nondet nondet) noexcept {
        ::foundation::core::Option<T> item = ring.try_pop(proof, nondet);
        if (item.is_some()) [[likely]] {
            return received_or<RingEmpty>(std::move(item));
        }
        if (!roster.is_closed()) [[likely]] {
            return Received<T>{RingEmpty{}};
        }
        return receive_after_close(ring, proof, nondet);
    }

    // A stream ends one time, so the walk after its end is cold.
    [[nodiscard]] CRUCIBLE_COLD static Received<T>
    receive_after_close(ring_type& ring, consumer_proof const& proof,
                        ::foundation::effects::cap::Nondet nondet) noexcept {
        return received_or<StreamEnded>(ring.try_pop(proof, nondet));
    }

    // The batch push of one of the producers: the first items of rest that the
    // free cells of the lane of its lease hold, which it drops from rest (the
    // batches).  Complexity: linear in the pushed items.
    [[nodiscard, gnu::always_inline]] static std::size_t push_batch(ring_type& /*ring*/,
                                                                    producer_proof const& /*proof*/, lane& lease,
                                                                    ::foundation::core::View<T const>& rest) noexcept {
        return lease.try_push_batch(rest);
    }

    // The batch receive of the one consumer (the batches): a visit in place of
    // one lane.  A visit with no item found each lane empty, and the walk after
    // the end of the stream reads each lane again.  Complexity: the cost of
    // body, and linear in the lanes.
    template <class Body>
        requires SpscRunBody<Body, T, ring_type>
    [[nodiscard, gnu::always_inline]] static Received<std::size_t>
    receive_batch(ring_type& ring, ProducerRoster const& roster, consumer_proof const& proof,
                  consumer_position& /*own*/, Body&& body, ::foundation::effects::cap::Nondet nondet) noexcept {
        return receive_batch_from_(roster,
                                   [&ring, &proof, &body, nondet] [[gnu::always_inline]] () noexcept -> std::size_t {
                                       return ring.try_visit(proof, nondet, body);
                                   });
    }

    // As receive, and it calls freed with the index of each lane whose tail it
    // published (the room of fixy/concurrent/MergeRing.h).  The parked form
    // wakes the producer of that lane there.
    template <class Freed>
        requires MergeFreedCall<Freed, typename ring_type::lane_index>
    [[nodiscard, gnu::always_inline]] static Received<T>
    receive_freeing(ring_type& ring, ProducerRoster const& roster, consumer_proof const& proof,
                    ::foundation::effects::cap::Nondet nondet, Freed& freed) noexcept {
        ::foundation::core::Option<T> item = ring.try_pop_freeing(proof, nondet, freed);
        if (item.is_some()) [[likely]] {
            return received_or<RingEmpty>(std::move(item));
        }
        if (!roster.is_closed()) [[likely]] {
            return Received<T>{RingEmpty{}};
        }
        return received_or<StreamEnded>(ring.try_pop_freeing(proof, nondet, freed));
    }

    // The end of one producer: its lane goes back to the set of the ring, and
    // the last producer of the roster closes the stream.  The handle gives its
    // share back to the pool after this call.  So when each share is back, no
    // lane is claimed, and a drain or the end of the ring after a withdrawal
    // of the producer root finds each lane free.
    CRUCIBLE_COLD static void end_producer(ring_type& /*ring*/, ProducerRoster& roster, lane&& lease) noexcept {
        static_cast<lane&&>(lease).release();
        roster.end_producer();
    }

    // True when the last producer handle ended and no handle opened the
    // channel after it.
    [[nodiscard]] static bool is_closed(ring_type const& /*ring*/, ProducerRoster const& roster) noexcept {
        return roster.is_closed();
    }

    // The drain of the merge ring: the items lane by lane, in the order of the
    // lane indexes, with a drop that holds no state.  Complexity: linear in
    // the count of the items and in the lanes.
    template <class Drop>
        requires ::foundation::linear::HoldsNoLinearValue<Drop>
    static void drain(ring_type& ring, consumer_proof const& proof, Drop&& drop) noexcept {
        ring.drain(proof, std::forward<Drop>(drop));
    }

    // The end of the share of a producer handle: it goes back to its pool.
    static void end_share(producer_share&& share) noexcept { producer_share const ended{std::move(share)}; }
};

// The proof of a pop of a form whose ring needs none from the channel: the
// MPMC ring of a pool claims each pop with a swap on its tail.
struct no_consumer_proof {};

template <RingValue T, std::size_t Capacity, typename ProducerTag, typename Brand, typename Owner>
struct channel_form_parts<ChannelForm::pool, T, Capacity, LaneCount{1}, ProducerTag, Brand, Owner> {
    using ring_type = MpmcRing<T, Capacity>;
    // The producer handle holds one share of the pool, which parks the
    // producer token, as in a merge.
    using producer_share = ::foundation::permissions::SharedPermissionGuard<ProducerTag, Brand>;
    using producer_pool = ::foundation::permissions::SharedPermissionPool<ProducerTag, Brand>;
    using lane = no_lane;
    using lane_proof = no_lane;
    // A push claims its ticket on the head, and a pop claims its ticket on
    // the tail, so neither side takes a proof from the channel.
    using producer_proof = no_producer_proof;
    using consumer_proof = no_consumer_proof;
    using consumer_position = no_consumer_position;
    using channel_discipline = ::fixy::row_discipline::mpmc_channel;
    using producer_discipline = ::fixy::row_discipline::mpmc_producer;
    using consumer_discipline = ::fixy::row_discipline::mpmc_consumer;
    // A push reads the head, and the turn word on the line of its cell.  A pop
    // reads the tail, the turn word on the line of its cell, and the roster.
    static constexpr std::size_t producer_lines = 1;
    static constexpr std::size_t consumer_lines = 2;

    // The texts of a claim that a live handle or a holder of the producer
    // root holds.
    static constexpr ::foundation::core::TextView drain_producer_text{
        "a drain of a pool channel while a recombined access or a deposit runs."};
    static constexpr ::foundation::core::TextView drain_consumer_text{
        "a drain of a pool channel while a recombined access runs."};
    static constexpr ::foundation::core::TextView access_text{
        "recombined access to a pool channel while a drain or a deposit of its producer root runs."};
    static constexpr ::foundation::core::TextView deposit_text{
        "a deposit of the producer root of a pool channel while a recombined access or a drain runs."};

    // The ring claims a ticket for each push, so a producer has no position.
    [[nodiscard]] static lane open_producer(ring_type const& /*ring*/, producer_proof const& /*proof*/) noexcept {
        return lane{::foundation::core::index<0>()};
    }

    // The push of one of the producers: the ring claims its ticket.
    [[nodiscard, gnu::always_inline]] static bool push(ring_type& ring, producer_proof const& /*proof*/,
                                                       lane const& /*lane*/, T const& item) noexcept {
        return ring.try_push(item);
    }

    // The pop of one of the consumers.  The schedule decides which consumer
    // reads which item, so the pop takes the tag of Nondet.
    [[nodiscard, gnu::always_inline]] static ::foundation::core::Option<T>
    pop(ring_type& ring, consumer_proof const& /*proof*/, consumer_position& /*own*/,
        ::foundation::effects::cap::Nondet nondet) noexcept {
        return ring.try_pop(nondet);
    }

    // The oldest item, RingEmpty, or StreamEnded after the last item,
    // as in a merge.  A producer publishes the turn word of each item before
    // its handle ends, and the read of the closed state of the roster is an
    // acquire, so StreamEnded comes only after the last item.  Two consumers
    // can both read it: the ring stays empty after the last item.
    [[nodiscard, gnu::always_inline]] static Received<T> receive(ring_type& ring, ProducerRoster const& roster,
                                                                 consumer_proof const& proof,
                                                                 consumer_position& /*own*/,
                                                                 ::foundation::effects::cap::Nondet nondet) noexcept {
        ::foundation::core::Option<T> item = ring.try_pop(nondet);
        if (item.is_some()) [[likely]] {
            return received_or<RingEmpty>(std::move(item));
        }
        if (!roster.is_closed()) [[likely]] {
            return Received<T>{RingEmpty{}};
        }
        return receive_after_close(ring, proof, nondet);
    }

    // A stream ends one time, so the pop after its end is cold.
    [[nodiscard]] CRUCIBLE_COLD static Received<T>
    receive_after_close(ring_type& ring, consumer_proof const& /*proof*/,
                        ::foundation::effects::cap::Nondet nondet) noexcept {
        return received_or<StreamEnded>(ring.try_pop(nondet));
    }

    // The end of one producer of the roster.  The last one closes the stream.
    CRUCIBLE_COLD static void end_producer(ring_type& /*ring*/, ProducerRoster& roster, lane&& /*lane*/) noexcept {
        roster.end_producer();
    }

    // True when the last producer handle ended and no handle opened the
    // channel after it.
    [[nodiscard]] static bool is_closed(ring_type const& /*ring*/, ProducerRoster const& roster) noexcept {
        return roster.is_closed();
    }

    // The drain of the MPMC ring, whose drop holds no state.  Complexity:
    // linear in the count of the items.
    template <class Drop>
        requires ::foundation::linear::HoldsNoLinearValue<Drop>
    static void drain(ring_type& ring, consumer_proof const& /*proof*/, Drop&& drop) noexcept {
        ring.drain(std::forward<Drop>(drop));
    }

    // The end of the share of a producer handle: it goes back to its pool.
    static void end_share(producer_share&& share) noexcept { producer_share const ended{std::move(share)}; }
};

template <RingValue T, std::size_t Capacity, LaneCount Lanes, typename ProducerTag, typename Brand, typename Owner>
struct channel_form_parts<ChannelForm::lanes, T, Capacity, Lanes, ProducerTag, Brand, Owner> {
    using ring_type = LaneRing<T, Capacity, Lanes, Owner>;
    // The producer handle holds one share of the pool, which parks the
    // producer token, and the proof of its lane.  The channel mints the proof
    // into the token of the lane, one time for each lane of a stream, so one
    // live producer handle holds the proof of each lane (the writers of
    // fixy/concurrent/LaneRing.h).
    using producer_share = ::foundation::permissions::SharedPermissionGuard<ProducerTag, Brand>;
    using producer_pool = ::foundation::permissions::SharedPermissionPool<ProducerTag, Brand>;
    using lane = typename ring_type::LaneProducer;
    using lane_proof = typename ring_type::LaneProof;
    // A push takes the proof of its lane, and the pop takes the proof of the
    // one consumer, which the channel mints for one call.
    using producer_proof = no_producer_proof;
    using consumer_proof = typename ring_type::consumer_proof;
    using consumer_position = no_consumer_position;
    using channel_discipline = ::fixy::row_discipline::lanes_channel;
    using producer_discipline = ::fixy::row_discipline::lanes_producer;
    using consumer_discipline = ::fixy::row_discipline::lanes_consumer;
    // A push reads the position in its handle and writes the head of its lane.  A
    // pop reads the turn, the position of the consumer beside its lane and the
    // tail of the lane, and the end word of the lane when the lane is empty.
    static constexpr std::size_t producer_lines = 2;
    static constexpr std::size_t consumer_lines = 4;

    // The texts of a claim that a live handle or a holder of the producer
    // root holds.
    static constexpr ::foundation::core::TextView drain_producer_text{
        "a drain of a lanes channel while a recombined access or a deposit runs."};
    static constexpr ::foundation::core::TextView drain_consumer_text{
        "a drain of a lanes channel while its consumer handle lives."};
    static constexpr ::foundation::core::TextView access_text{
        "recombined access to a lanes channel while a drain or a deposit of its producer root runs."};
    static constexpr ::foundation::core::TextView deposit_text{
        "a deposit of the producer root of a lanes channel while a recombined access or a drain runs."};

    // The ring keeps the position of its consumer.
    [[nodiscard]] static consumer_position open_consumer(ring_type const& /*ring*/,
                                                         consumer_proof const& /*proof*/) noexcept {
        return {};
    }
    static void end_consumer(ring_type& /*ring*/, consumer_proof const& /*proof*/,
                             consumer_position&& /*own*/) noexcept {}

    // The push of the one producer of a lane, with the proof and the position
    // of the lane.
    [[nodiscard, gnu::always_inline]] static bool push(ring_type& ring, producer_proof const& /*proof*/, lane& producer,
                                                       T const& item) noexcept {
        return ring.try_push(producer, item);
    }

    // The pop of the one consumer, in the order of the turn of the lanes.
    [[nodiscard, gnu::always_inline]] static ::foundation::core::Option<T>
    pop(ring_type& ring, consumer_proof const& proof, consumer_position& /*own*/) noexcept {
        return ring.try_pop(proof);
    }

    // The next item, RingEmpty while the lane of the turn is empty and
    // open, or StreamEnded after the last item of the last lane.  The ring
    // of lanes tells the end of its stream itself.
    [[nodiscard, gnu::always_inline]] static Received<T> receive(ring_type& ring, ProducerRoster const& /*roster*/,
                                                                 consumer_proof const& proof,
                                                                 consumer_position& /*own*/) noexcept {
        return ring.try_receive(proof);
    }

    // The end of the producer of a lane ends the lane, with the proof that
    // the token of the lane gave its handle.
    CRUCIBLE_COLD static void end_producer(ring_type& ring, ProducerRoster& /*roster*/, lane&& lane_proof) noexcept {
        ring.end_lane(static_cast<lane&&>(lane_proof));
    }

    // True when each lane ended.
    [[nodiscard]] static bool is_closed(ring_type const& ring, ProducerRoster const& /*roster*/) noexcept {
        return ring.is_each_lane_ended();
    }

    // The drain of the ring of lanes: the items in the order of the turn, and
    // then the end of the drain, which tells if each lane ended and opened
    // again (the drain of fixy/concurrent/LaneRing.h).  The drop can hold
    // state.  Complexity: linear in the count of the items.
    template <class Drop>
        requires ::foundation::linear::HoldsNoLinearValue<Drop>
    [[nodiscard]] static LaneDrainEnd drain(ring_type& ring, consumer_proof const& proof, Drop&& drop) noexcept {
        return ring.drain(proof, std::forward<Drop>(drop));
    }

    // The end of the share of a producer handle: it goes back to its pool.
    static void end_share(producer_share&& share) noexcept { producer_share const ended{std::move(share)}; }
};

// The pops of a consumer handle of payload T.  Each form gives one
// declaration of each pop, so fixy/concurrent/HandleTraits.h reads the
// consumer pole and its payload off the address of the member.  The handle
// gives the body of each pop in its private pop_ and receive_, and it
// befriends its own specialization of this base.
template <ChannelForm Form, typename T, typename Handle>
class consumer_pops;

// The body of a batch receive (the batches): the body of a lent run of cells,
// over a value that a ring lends.  The consumer end is linear, so the gate of a
// lent run refuses a body that borrows it, and the last gate refuses a body that
// holds it behind an erased object.  The ring also refuses a body that reaches a
// writer of the ring or of the position of its consumer (SpscRunBody).
template <class Body, class T>
concept BatchBody = ::foundation::core::RingLendValue<T> && ::foundation::core::CellRunBody<Body, T>
                 && ::foundation::core::ReachesNoErasedObject<Body>;

template <typename T, typename Handle>
class consumer_pops<ChannelForm::wire, T, Handle> {
public:
    // The oldest item, or no value when the ring is empty.  It does not tell
    // an empty ring from a closed channel: try_receive does.
    [[nodiscard]] CRUCIBLE_HOT ::foundation::core::Option<T> try_pop() noexcept {
        return static_cast<Handle&>(*this).pop_();
    }

    // The oldest item, RingEmpty, or StreamEnded after the last item
    // of a closed channel (the end of the stream of fixy/concurrent/
    // ChannelEnd.h).
    [[nodiscard]] CRUCIBLE_HOT Received<T> try_receive() noexcept { return static_cast<Handle&>(*this).receive_(); }

    // Lends the oldest items to body, in place, in one or more calls of body:
    // their count, at least one, RingEmpty, or StreamEnded after the
    // last item (the batches).
    // Complexity: the cost of body over the items.
    template <class Body>
        requires BatchBody<Body, T>
    [[nodiscard, gnu::hot]] Received<std::size_t> try_receive_batch(Body&& body) noexcept {
        return static_cast<Handle&>(*this).receive_batch_(static_cast<Body&&>(body));
    }
};

// The pops of the lanes form take no tag, as the pops of a wire do: the
// order of the items is a function of the items of each lane (the order of
// fixy/concurrent/LaneRing.h).
template <typename T, typename Handle>
class consumer_pops<ChannelForm::lanes, T, Handle> {
public:
    // The next item of the merged stream, or no value while the lane of the
    // turn is empty.  It does not tell a wait from the end: try_receive does.
    [[nodiscard]] CRUCIBLE_HOT ::foundation::core::Option<T> try_pop() noexcept {
        return static_cast<Handle&>(*this).pop_();
    }

    // The next item, RingEmpty while the lane of the turn is empty and
    // open, or StreamEnded after the last item of the last lane.
    [[nodiscard]] CRUCIBLE_HOT Received<T> try_receive() noexcept { return static_cast<Handle&>(*this).receive_(); }
};

// A pop of a merge is a merge.  The order of the items of many producers
// depends on the schedule, so two runs with the same inputs can pop two
// sequences.  Thus each pop takes the bare tag of Nondet, and only a context
// whose row holds Nondet gives one.  The tag is an empty value, so the call
// costs what a pop with no argument costs.
template <typename T, typename Handle>
class consumer_pops<ChannelForm::merge, T, Handle> {
public:
    // The pops of the wire form, with the tag of Nondet.
    [[nodiscard]] CRUCIBLE_HOT ::foundation::core::Option<T>
    try_pop(::foundation::effects::cap::Nondet nondet) noexcept {
        return static_cast<Handle&>(*this).pop_(nondet);
    }

    [[nodiscard]] CRUCIBLE_HOT Received<T> try_receive(::foundation::effects::cap::Nondet nondet) noexcept {
        return static_cast<Handle&>(*this).receive_(nondet);
    }

    // The batch receive of the wire form, with the tag of Nondet.  The items
    // are a prefix of the items that a row of single pops would give at the
    // same time (the order of a receive of fixy/concurrent/MergeRing.h).
    // Complexity: the cost of body, and linear in the lanes.
    template <class Body>
        requires BatchBody<Body, T>
    [[nodiscard, gnu::hot]] Received<std::size_t> try_receive_batch(::foundation::effects::cap::Nondet nondet,
                                                                    Body&& body) noexcept {
        return static_cast<Handle&>(*this).receive_batch_(static_cast<Body&&>(body), nondet);
    }
};

// The wait of a consumer handle of payload T.  The oldest item, or
// StreamEnded after the last item of a closed channel.  While the channel
// is empty and open, the call waits by Policy (the policy of
// fixy/concurrent/EventCount.h): it spins for the time of the policy and then
// parks on events.  The condition of the wait is a receive,
// so the receive after the entry of a park in the count takes each item and
// the end that came before the entry.  A channel whose producers notify
// events after each push and after their close then loses no wake.  The gate
// of the policy refuses a context of the hot path,
// because that context owns no Block.  A merge gives the tag of Nondet after
// events, as its pops do.  The handle gives the body of each receive in its
// private receive_, and it befriends its own specialization of this base.
//
// A consumer end of a pool has no such wait.  Its share is no proof of the
// channel, so the door check of foundation/Transfer.h reads each member
// template of the end, and it cannot read the parameters of this template.
// A worker of a pool waits through its own loop of receives.
template <ChannelForm Form, typename T, typename Handle>
class consumer_waits {
public:
    template <WaitPolicy Policy = DefaultSpin, class Ctx, typename... PopTag>
        requires CtxFitsWaitPolicy<Ctx, Policy>
              && (sizeof...(PopTag) == (Form == ChannelForm::merge ? std::size_t{1} : std::size_t{0}))
    [[nodiscard]] ::foundation::core::OneOf<T, StreamEnded> receive_waiting(Ctx const& ctx, EventCount& events,
                                                                            PopTag... tag) noexcept {
        return receive_by_waiting<Policy, T>(
            ctx, events, [this, tag...]() noexcept { return static_cast<Handle*>(this)->receive_(tag...); });
    }
};

template <typename T, typename Handle>
class consumer_waits<ChannelForm::pool, T, Handle> {};

// The two doors of a consumer handle of the lanes form, which no other form
// has: a receive that tells the producer of each lane whose tail it published,
// and the test of the next receive (the room of fixy/concurrent/LaneRing.h).
// Each other form gets an empty base, so a consumer end of a pool has no
// member template that the door check of foundation/Transfer.h cannot read
// (consumer_waits).  The handle gives the ring of its lanes and the proof of
// its one consumer in its private lane_ring_ and prove_lane_consumer_, and it
// befriends its own specialization of this base.
template <ChannelForm Form, typename T, typename Handle, typename Lane>
class consumer_lane_doors {};

template <typename T, typename Handle, typename Lane>
class consumer_lane_doors<ChannelForm::lanes, T, Handle, Lane> {
public:
    // As try_receive, and it calls freed with the index of each lane after it
    // published the tail of that lane.  The parked form wakes the producer of
    // the lane there.  The ring reads the same gate of freed (LaneFreedCall of
    // fixy/concurrent/LaneRing.h).
    template <class Freed>
        requires LaneFreedCall<Freed, Lane>
    [[nodiscard, gnu::hot]] Received<T> try_receive_freeing(Freed&& freed) noexcept {
        ::foundation::linear::lend_kept(freed);
        return static_cast<Handle*>(this)->lane_ring_().try_receive_freeing(Handle::prove_lane_consumer_(),
                                                                            static_cast<Freed&&>(freed));
    }

    // True when the next receive gives an item or the end of the stream.
    // Before a false answer it publishes each tail and calls freed, so the
    // caller can park after it.  freed passes the gate of try_receive_freeing.
    template <class Freed>
        requires LaneFreedCall<Freed, Lane>
    [[nodiscard]] bool is_next_ready(Freed&& freed) noexcept {
        ::foundation::linear::lend_kept(freed);
        return static_cast<Handle*>(this)->lane_ring_().is_next_ready(Handle::prove_lane_consumer_(),
                                                                      static_cast<Freed&&>(freed));
    }

    // A freed that can keep a borrow binds to the overload of its door, so the
    // refusal gives its reason.
    template <class Freed>
        requires StoringFreedCall<Freed, Lane>
    void try_receive_freeing(Freed&&) = delete(CRUCIBLE_STORING_BODY_REFUSAL);
    template <class Freed>
        requires StoringFreedCall<Freed, Lane>
    void is_next_ready(Freed&&) = delete(CRUCIBLE_STORING_BODY_REFUSAL);
};

// The door of a consumer handle of a merge that the other forms do not have:
// a receive that tells the producer of each lane whose tail it published (the
// room of fixy/concurrent/MergeRing.h).  A caller that parks its producers wakes
// the producer of that lane there.  The pop of a merge reads the schedule, so
// the door takes the tag of Nondet, as the pops of a merge do.
template <typename T, typename Handle, typename Lane>
class consumer_lane_doors<ChannelForm::merge, T, Handle, Lane> {
public:
    // As try_receive, and it calls freed with the index of each lane after it
    // published the tail of that lane (MergeFreedCall of
    // fixy/concurrent/MergeRing.h).
    template <class Freed>
        requires MergeFreedCall<Freed, Lane>
    [[nodiscard, gnu::hot]] Received<T> try_receive_freeing(::foundation::effects::cap::Nondet nondet,
                                                            Freed&& freed) noexcept {
        ::foundation::linear::lend_kept(freed);
        return static_cast<Handle*>(this)->receive_freeing_(nondet, freed);
    }

    // The overload of a freed that can keep a borrow, as in the lanes form.
    template <class Freed>
        requires StoringFreedCall<Freed, Lane>
    void try_receive_freeing(::foundation::effects::cap::Nondet, Freed&&) = delete(CRUCIBLE_STORING_BODY_REFUSAL);
};

// A pop of a pool is a merge, as a pop of a merge is, and the schedule also
// decides which consumer reads which item.  So each pop takes the bare tag of
// Nondet.
template <typename T, typename Handle>
class consumer_pops<ChannelForm::pool, T, Handle> {
public:
    // The pops of the merge form.
    [[nodiscard]] CRUCIBLE_HOT ::foundation::core::Option<T>
    try_pop(::foundation::effects::cap::Nondet nondet) noexcept {
        return static_cast<Handle&>(*this).pop_(nondet);
    }

    [[nodiscard]] CRUCIBLE_HOT Received<T> try_receive(::foundation::effects::cap::Nondet nondet) noexcept {
        return static_cast<Handle&>(*this).receive_(nondet);
    }
};

}  // namespace detail

// A value of a channel: a value of a ring that moves to another thread
// (foundation/Transfer.h), because a push on one thread gives it to a pop on
// another thread.  The producer can end before the pop, so the value holds
// no borrow: it is SendableOwned, and an owner such as the cell of the word
// of a Box passes.
template <class T>
concept ChannelValue = RingValue<T> && ::foundation::transfer::Sendable<T> && ::foundation::transfer::SendableOwned<T>;

namespace detail {

// The count of the lanes of a channel: the one count of the lanes form and of
// the merge form, and one lane for each other form.
template <LaneCount... Lanes>
inline constexpr LaneCount lane_count_of_v = LaneCount{1};
template <LaneCount Lanes>
inline constexpr LaneCount lane_count_of_v<Lanes> = Lanes;

// The facts of a channel of each form over its ring (foundation/alloc/PlaceFacts.h).
//   - A ring can hold more items than its capacity (most_items of
//     fixy/concurrent/WireRing.h).
//   - Each push of a full ring refuses its item.
//   - A consumer holds back the items that a visit lends to its body, the pops of one
//     line of a StreamRing, and the pops of a lane before the publish of its tail.  A
//     consumer of a merge publishes the tail of a lane when it leaves the lane.
//   - Many consumers free their cells in no order.
template <ChannelForm Form, class Ring, LaneCount Lanes>
[[nodiscard]] consteval ::foundation::alloc::PlaceFacts place_facts_of_channel_() noexcept {
    using ::foundation::alloc::EndOrder;
    using ::foundation::alloc::SideCount;
    using ::foundation::core::ElementCount;
    std::size_t places = Ring::channel_capacity;
    if constexpr (requires { Ring::most_items; }) places = Ring::most_items;
    std::size_t held = 0;
    if constexpr (requires { Ring::visit_bound; }) held = Ring::visit_bound;
    if constexpr (requires { Ring::line_items; }) held = ::foundation::core::max(held, Ring::line_items);
    if constexpr (requires { Ring::tail_interval; }) {
        held = (Ring::tail_interval - 1) * (Form == ChannelForm::lanes ? static_cast<std::size_t>(Lanes) : 1);
    }
    return ::foundation::alloc::PlaceFacts{
        .places = ElementCount{places},
        .starters = Form == ChannelForm::wire ? SideCount::one : SideCount::many,
        .enders = Form == ChannelForm::pool ? SideCount::many : SideCount::one,
        .order = Form == ChannelForm::pool ? EndOrder::none : EndOrder::first_in_first_out,
        .when_full = ::foundation::alloc::FullAnswer::refuses,
        .held_by_ender = ElementCount{::foundation::core::min(held, places)},
    };
}

}  // namespace detail

// True when the counts of the lanes fit the form: one count for the lanes form
// and for the merge form, and none for each other form.  The count of a merge
// has no default: it bounds the live producer handles, so each caller states
// its bound.
template <ChannelForm Form, LaneCount... Lanes>
concept LanesFitForm =
    sizeof...(Lanes) == (Form == ChannelForm::lanes || Form == ChannelForm::merge ? std::size_t{1} : std::size_t{0});

// The handles of the two roles (frame doors).  The definitions follow the
// channel.
template <class Channel, ::foundation::brand::IsBrand Scope>
class ProducerHandle;
template <class Channel, ::foundation::brand::IsBrand Scope>
class ConsumerHandle;

// A channel of the form Form.  Each channel family states its form in
// channel_form.
template <class Channel, ChannelForm Form>
concept ChannelOfForm = requires { Channel::channel_form; } && (Channel::channel_form == Form);

// A channel whose producer door lends a share of the pool of its producer
// side with the tag of Nondet: a merge and a pool.
template <class Channel>
concept PooledProducerChannel = ChannelOfForm<Channel, ChannelForm::merge> || ChannelOfForm<Channel, ChannelForm::pool>;

// A channel whose consumer door lends a share of the pool of its consumer
// side with the tag of Nondet: a pool.  The consumer door of each other form
// takes the linear consumer token.
template <class Channel>
concept PooledConsumerChannel = ChannelOfForm<Channel, ChannelForm::pool>;

// A body of a frame door that the caller gives up, and that reaches an owner of
// the channel that it can write (ReachesNoOwnerOf of foundation/core/ChannelOwner.h).
// The owner twin of each door binds to it.
template <class Body, class Channel>
concept OwnerReachingBody = requires { Channel::channel_form; } && (!std::is_lvalue_reference_v<Body>)
                         && (!::foundation::core::ReachesNoOwnerOf<Body, Channel>);

namespace detail {

// The handle that a frame door of the channel gives its body on the scope
// brand Scope.  Each channel family names its handles through the member
// alias templates producer_handle and consumer_handle.
template <class Channel, class Scope>
using producer_handle_of_t = typename Channel::template producer_handle<Scope>;
template <class Channel, class Scope>
using consumer_handle_of_t = typename Channel::template consumer_handle<Scope>;

// One type for each lane of a set of lane tokens.
template <class Token, std::size_t Lane>
struct token_of_lane_ {
    using type = Token;
};

template <class Token, class Lanes>
struct lane_tokens_;

template <class Token, std::size_t... Lane>
struct lane_tokens_<Token, std::index_sequence<Lane...>> {
    using type = ::foundation::core::Record<typename token_of_lane_<Token, Lane>::type...>;
};

}  // namespace detail

// A set of lane tokens of a lanes channel: one token for each lane, in the
// order of the lanes (lane tokens).  A caller takes the tokens with a binding,
// auto [first, second] = std::move(tokens).  The alias stands outside the
// channel, so no class of the channel names a Record of its tokens while the
// channel is incomplete.
template <class Channel>
using lane_tokens_t =
    typename detail::lane_tokens_<typename Channel::LaneToken,
                                  std::make_index_sequence<static_cast<std::size_t>(Channel::lane_count)>>::type;

// A token of a lane that a door takes by move: the token of a lanes channel,
// as an rvalue (lane tokens).  The token names its channel, and the channel
// names its token type.
template <class Token>
concept LaneTokenByMove = !std::is_reference_v<Token> && !std::is_const_v<Token> && requires {
    typename Token::channel_type;
    typename Token::channel_type::lane_token;
} && std::same_as<Token, typename Token::channel_type::lane_token>;

namespace detail {

template <class Lent>
inline constexpr bool is_option_v = false;
template <class Payload>
inline constexpr bool is_option_v<::foundation::core::Option<Payload>> = true;

}  // namespace detail

// The key of the claim doors of a channel (the definition below).
class ChannelFrameKey;

// A token of a lane whose channel can refuse the lend of a producer: the lend
// of the channel gives an Option of a share, which is no value while the
// producer root is out of the pool.  A channel whose lend gives the share
// itself, such as the parked form of fixy/concurrent/ParkedChannel.h, which
// has no door that takes its root out, lends with no refusal.
template <class Token>
concept LaneLendCanRefuse =
    LaneTokenByMove<Token>
    && requires(ChannelFrameKey const& key, ::foundation::effects::cap::Nondet nondet, Token const& token) {
           requires detail::is_option_v<decltype(Token::channel_type::lend_producer(key, nondet, token))>;
       };

// The refusal of the producer door of a lanes channel while the producer root
// is out of the pool: the token of the lane, which no door used, and the body
// when the door gives it back (LendGivesBodyBack).  The caller opens the lane
// with the token after the deposit of the root.  Body is void for a body that
// ended in the door.  The caller names each field, so the token and the body
// cannot swap.
template <class Token, class Body>
struct RefusedLaneLend {
    Token token;
    Body body;
};

template <class Token>
struct RefusedLaneLend<Token, void> {
    Token token;
};

namespace detail {

// The result of the producer door of a lanes channel: the value of the body,
// or the refusal with the token, and with the body that the door gives back.
// The token comes back on each refusal, so the result is a Result for each
// body.
template <class Token, class Body, class Given>
using lane_lend_result_t = ::foundation::core::Result<
    ::foundation::core::body_value_t<Given>,
    RefusedLaneLend<Token, std::conditional_t<LendGivesBodyBack<Body>, std::remove_cvref_t<Body>, void>>>;

// The result of a producer door of a lanes channel that lent no producer: the
// token back, with the body or after the end of the body in the door.
template <class Token, class Body, class Given>
[[nodiscard]] constexpr lane_lend_result_t<Token, Body, Given> refuse_lane_lend_(Token&& token, Body&& body) noexcept {
    if constexpr (LendGivesBodyBack<Body>) {
        return ::foundation::core::err(RefusedLaneLend<Token, std::remove_cvref_t<Body>>{
            .token = static_cast<Token&&>(token), .body = static_cast<Body&&>(body)});
    } else {
        end_unlent_body_(static_cast<Body&&>(body));
        return ::foundation::core::err(RefusedLaneLend<Token, void>{.token = static_cast<Token&&>(token)});
    }
}

// The result of the body of a frame door: with the producer handle, with the
// producer handle of a lane, with the consumer handle, and with the two ends.
// The door calls the body through the once door, so the result is the result
// of that call (once_result_t of foundation/Linear.h).
template <class Body, class Channel, class Scope>
using producer_body_result_t = ::foundation::linear::once_result_t<Body, producer_handle_of_t<Channel, Scope>>;
template <class Body, class Token, class Scope>
using lane_body_result_t =
    ::foundation::linear::once_result_t<Body, producer_handle_of_t<typename Token::channel_type, Scope>>;
template <class Body, class Channel, class Scope>
using consumer_body_result_t = ::foundation::linear::once_result_t<Body, consumer_handle_of_t<Channel, Scope>>;
template <class Body, class Channel, class Scope>
using ends_body_result_t = ::foundation::linear::once_result_t<Body, producer_handle_of_t<Channel, Scope>,
                                                               consumer_handle_of_t<Channel, Scope>>;

}  // namespace detail

// The producer door of a wire (frame doors).  The producer token opens the
// end, and the body gets its handle.
template <class... Refused, class Channel, class Body, ::foundation::brand::IsBrand Scope = CRUCIBLE_SCOPE_BRAND>
    requires(sizeof...(Refused) == 0) && ChannelOfForm<Channel, ChannelForm::wire>
         && HandleFrameLeaves<Body, Scope, detail::producer_handle_of_t<Channel, Scope>>
         && ::foundation::core::ReachesNoOwnerOf<Body, Channel>
auto with_producer(
    Channel& channel,
    ::foundation::permissions::Permission<typename Channel::producer_tag, typename Channel::brand_type>&& token,
    Body&& body) noexcept
    -> ::foundation::core::scope_result_t<Scope, detail::producer_body_result_t<Body, Channel, Scope>>;

// The producer door of a merge (frame doors).  It lends a share of the pool,
// and it gives no value while the producer root is out of the pool.  Then a
// body that holds a linear value and no borrow comes back in the error of the
// result (lend_result_t), and each other body ends in the door: a borrowing
// body ends each linear value through its own drop door.  That end is sound,
// because no value that owes a consume can end there (LendDoorBody).
template <class... Refused, class Channel, class Body, ::foundation::brand::IsBrand Scope = CRUCIBLE_SCOPE_BRAND>
    requires(sizeof...(Refused) == 0) && PooledProducerChannel<Channel>
         && HandleFrameLeaves<Body, Scope, detail::producer_handle_of_t<Channel, Scope>> && LendDoorBody<Body>
         && ::foundation::core::ReachesNoOwnerOf<Body, Channel>
[[nodiscard]] auto with_producer(Channel& channel, ::foundation::effects::cap::Nondet nondet, Body&& body) noexcept
    -> ::foundation::core::scope_result_t<
        Scope, detail::lend_result_t<Body, detail::producer_body_result_t<Body, Channel, Scope>>>;

// The producer door of a lanes channel (frame doors).  The token of a lane
// names its channel, so the door takes no channel (lane tokens).  It lends a
// share of the pool of that channel for the producer of the lane, and it
// refuses while the producer root is out of the pool.  The refusal gives the
// token back (RefusedLaneLend).  A body that holds a linear value and no
// borrow comes back beside the token, and each other body ends in the door: a
// borrowing body ends each linear value through its own drop door.  That end
// is sound, because no value that owes a consume can end there
// (LendDoorBody).  The handle holds the proof of the lane, and its end ends
// the lane and the token.
template <class... Refused, class Token, class Body, ::foundation::brand::IsBrand Scope = CRUCIBLE_SCOPE_BRAND>
    requires(sizeof...(Refused) == 0) && LaneLendCanRefuse<Token>
         && HandleFrameLeaves<Body, Scope, detail::producer_handle_of_t<typename Token::channel_type, Scope>>
         && LendDoorBody<Body> && ::foundation::core::ReachesNoOwnerOf<Body, typename Token::channel_type>
[[nodiscard]] auto with_producer(::foundation::effects::cap::Nondet nondet, Token&& token, Body&& body) noexcept
    -> ::foundation::core::scope_result_t<
        Scope, detail::lane_lend_result_t<Token, Body, detail::lane_body_result_t<Body, Token, Scope>>>;

// The producer door of a lanes channel whose lend does not refuse, such as
// the parked form (LaneLendCanRefuse).  It gives the result of the body, as
// the door of a wire does, and no refusal drops the body.
template <class... Refused, class Token, class Body, ::foundation::brand::IsBrand Scope = CRUCIBLE_SCOPE_BRAND>
    requires(sizeof...(Refused) == 0) && LaneTokenByMove<Token> && (!LaneLendCanRefuse<Token>)
         && HandleFrameLeaves<Body, Scope, detail::producer_handle_of_t<typename Token::channel_type, Scope>>
         && ::foundation::core::ReachesNoOwnerOf<Body, typename Token::channel_type>
auto with_producer(::foundation::effects::cap::Nondet nondet, Token&& token, Body&& body) noexcept
    -> ::foundation::core::scope_result_t<Scope, detail::lane_body_result_t<Body, Token, Scope>>;

// The consumer door of each form (frame doors).  The consumer token opens the
// end, and the body gets its handle.
template <class... Refused, class Channel, class Body, ::foundation::brand::IsBrand Scope = CRUCIBLE_SCOPE_BRAND>
    requires(sizeof...(Refused) == 0) && (!PooledConsumerChannel<Channel>)
         && HandleFrameLeaves<Body, Scope, detail::consumer_handle_of_t<Channel, Scope>>
         && ::foundation::core::ReachesNoOwnerOf<Body, Channel>
auto with_consumer(
    Channel& channel,
    ::foundation::permissions::Permission<typename Channel::consumer_tag, typename Channel::brand_type>&& token,
    Body&& body) noexcept
    -> ::foundation::core::scope_result_t<Scope, detail::consumer_body_result_t<Body, Channel, Scope>>;

// The consumer door of a pool (frame doors).  It lends a share of the pool of
// the consumer side, and it gives no value while the consumer root is out of
// that pool, as the producer door of a merge does for its producer side.
template <class... Refused, class Channel, class Body, ::foundation::brand::IsBrand Scope = CRUCIBLE_SCOPE_BRAND>
    requires(sizeof...(Refused) == 0) && PooledConsumerChannel<Channel>
         && HandleFrameLeaves<Body, Scope, detail::consumer_handle_of_t<Channel, Scope>> && LendDoorBody<Body>
         && ::foundation::core::ReachesNoOwnerOf<Body, Channel>
[[nodiscard]] auto with_consumer(Channel& channel, ::foundation::effects::cap::Nondet nondet, Body&& body) noexcept
    -> ::foundation::core::scope_result_t<
        Scope, detail::lend_result_t<Body, detail::consumer_body_result_t<Body, Channel, Scope>>>;

// The door of the two ends of a wire (frame doors).  The body gets the
// producer handle and the consumer handle of one frame.
template <class... Refused, class Channel, class Body, ::foundation::brand::IsBrand Scope = CRUCIBLE_SCOPE_BRAND>
    requires(sizeof...(Refused) == 0) && ChannelOfForm<Channel, ChannelForm::wire>
         && HandleFrameLeaves<Body, Scope, detail::producer_handle_of_t<Channel, Scope>,
                              detail::consumer_handle_of_t<Channel, Scope>>
         && ::foundation::core::ReachesNoOwnerOf<Body, Channel>
auto with_ends(Channel& channel,
               ::foundation::permissions::Permission<typename Channel::producer_tag, typename Channel::brand_type>&&
                   producer_token,
               ::foundation::permissions::Permission<typename Channel::consumer_tag, typename Channel::brand_type>&&
                   consumer_token,
               Body&& body) noexcept
    -> ::foundation::core::scope_result_t<Scope, detail::ends_body_result_t<Body, Channel, Scope>>;

// A body that the caller names binds to these overloads, so the refusal
// gives its reason.
template <class... Refused, class Channel, class Body, ::foundation::brand::IsBrand Scope = CRUCIBLE_SCOPE_BRAND>
    requires(sizeof...(Refused) == 0) && ChannelOfForm<Channel, ChannelForm::wire>
             && HandleNamedFrameBody<Body, detail::producer_handle_of_t<Channel, Scope>>
void with_producer(
    Channel& channel,
    ::foundation::permissions::Permission<typename Channel::producer_tag, typename Channel::brand_type>&& token,
    Body&& body) = delete(CRUCIBLE_HANDLE_FRAME_NAMED_BODY_REFUSAL);

template <class... Refused, class Channel, class Body, ::foundation::brand::IsBrand Scope = CRUCIBLE_SCOPE_BRAND>
    requires(sizeof...(Refused) == 0) && PooledProducerChannel<Channel>
             && HandleNamedFrameBody<Body, detail::producer_handle_of_t<Channel, Scope>>
void with_producer(Channel& channel, ::foundation::effects::cap::Nondet nondet,
                   Body&& body) = delete(CRUCIBLE_HANDLE_FRAME_NAMED_BODY_REFUSAL);

template <class... Refused, class Token, class Body, ::foundation::brand::IsBrand Scope = CRUCIBLE_SCOPE_BRAND>
    requires(sizeof...(Refused) == 0) && LaneTokenByMove<Token>
             && HandleNamedFrameBody<Body, detail::producer_handle_of_t<typename Token::channel_type, Scope>>
void with_producer(::foundation::effects::cap::Nondet nondet, Token&& token,
                   Body&& body) = delete(CRUCIBLE_HANDLE_FRAME_NAMED_BODY_REFUSAL);

template <class... Refused, class Channel, class Body, ::foundation::brand::IsBrand Scope = CRUCIBLE_SCOPE_BRAND>
    requires(sizeof...(Refused) == 0) && (!PooledConsumerChannel<Channel>)
             && HandleNamedFrameBody<Body, detail::consumer_handle_of_t<Channel, Scope>>
void with_consumer(
    Channel& channel,
    ::foundation::permissions::Permission<typename Channel::consumer_tag, typename Channel::brand_type>&& token,
    Body&& body) = delete(CRUCIBLE_HANDLE_FRAME_NAMED_BODY_REFUSAL);

template <class... Refused, class Channel, class Body, ::foundation::brand::IsBrand Scope = CRUCIBLE_SCOPE_BRAND>
    requires(sizeof...(Refused) == 0) && PooledConsumerChannel<Channel>
             && HandleNamedFrameBody<Body, detail::consumer_handle_of_t<Channel, Scope>>
void with_consumer(Channel& channel, ::foundation::effects::cap::Nondet nondet,
                   Body&& body) = delete(CRUCIBLE_HANDLE_FRAME_NAMED_BODY_REFUSAL);

template <class... Refused, class Channel, class Body, ::foundation::brand::IsBrand Scope = CRUCIBLE_SCOPE_BRAND>
    requires(sizeof...(Refused) == 0) && ChannelOfForm<Channel, ChannelForm::wire>
             && HandleNamedFrameBody<Body, detail::producer_handle_of_t<Channel, Scope>,
                                     detail::consumer_handle_of_t<Channel, Scope>>
void with_ends(Channel& channel,
               ::foundation::permissions::Permission<typename Channel::producer_tag, typename Channel::brand_type>&&
                   producer_token,
               ::foundation::permissions::Permission<typename Channel::consumer_tag, typename Channel::brand_type>&&
                   consumer_token,
               Body&& body) = delete(CRUCIBLE_HANDLE_FRAME_NAMED_BODY_REFUSAL);

// A body that can end the channel binds to these overloads, so the refusal gives
// its reason (the owner of the channel).  The overloads read only the captures of
// the body, so they compile no body.
template <class... Refused, class Channel, class Token, class Body>
    requires(sizeof...(Refused) == 0) && OwnerReachingBody<Body, Channel>
void with_producer(Channel& channel, Token&& token, Body&& body) = delete(CRUCIBLE_CHANNEL_OWNER_BODY_REFUSAL);

template <class... Refused, class Token, class Body>
    requires(sizeof...(Refused) == 0) && LaneTokenByMove<Token> && OwnerReachingBody<Body, typename Token::channel_type>
void with_producer(::foundation::effects::cap::Nondet nondet, Token&& token,
                   Body&& body) = delete(CRUCIBLE_CHANNEL_OWNER_BODY_REFUSAL);

template <class... Refused, class Channel, class Token, class Body>
    requires(sizeof...(Refused) == 0) && OwnerReachingBody<Body, Channel>
void with_consumer(Channel& channel, Token&& token, Body&& body) = delete(CRUCIBLE_CHANNEL_OWNER_BODY_REFUSAL);

template <class... Refused, class Channel, class Body>
    requires(sizeof...(Refused) == 0) && OwnerReachingBody<Body, Channel>
void with_ends(Channel& channel,
               ::foundation::permissions::Permission<typename Channel::producer_tag, typename Channel::brand_type>&&
                   producer_token,
               ::foundation::permissions::Permission<typename Channel::consumer_tag, typename Channel::brand_type>&&
                   consumer_token,
               Body&& body) = delete(CRUCIBLE_CHANNEL_OWNER_BODY_REFUSAL);

// A drop of the drain of a channel of the form Form: it takes each item and
// does not throw.  The drop of a merge and of a pool is empty, because the
// order of its items reads the merge.  A body of the recombined access takes
// the ring of the access.
template <class Drop, class T, ChannelForm Form>
concept ChannelDrainDrop =
    ((Form != ChannelForm::merge && Form != ChannelForm::pool) || __is_empty(__remove_cvref(Drop)))
    && ::foundation::linear::LentNothrowCall<Drop&, T>;
template <class Body, class Ring>
concept RecombinedAccessBody = ::foundation::linear::LentCall<Body, Ring&>;

// The key of the claim doors of a channel (frame doors).  Its constructor is
// private, and its only friends are the frame doors, so only a frame door
// calls a claim door of a channel.  A claim door takes the key by reference to
// const, so a channel that passes the key on to its inner channel copies
// nothing, and the key does not copy.  Its constructor is user-provided, and
// its seal makes its assignment user-provided, so no byte route, such as
// std::bit_cast, builds a key.  Each handle names the key as its one friend,
// and only build_handle_, a private door of the key, calls the constructor of
// a handle.
class ChannelFrameKey final {
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};

    constexpr ChannelFrameKey() noexcept {}

    // The handle of a frame over the end that a claim door gave.
    template <class Handle, class End>
    [[nodiscard]] static constexpr Handle build_handle_(End&& end) noexcept {
        return Handle{static_cast<End&&>(end)};
    }

    template <class... Refused, class Channel, class Body, ::foundation::brand::IsBrand Scope>
        requires(sizeof...(Refused) == 0) && ChannelOfForm<Channel, ChannelForm::wire>
             && HandleFrameLeaves<Body, Scope, detail::producer_handle_of_t<Channel, Scope>>
             && ::foundation::core::ReachesNoOwnerOf<Body, Channel>
    friend auto with_producer(
        Channel& channel,
        ::foundation::permissions::Permission<typename Channel::producer_tag, typename Channel::brand_type>&& token,
        Body&& body) noexcept
        -> ::foundation::core::scope_result_t<Scope, detail::producer_body_result_t<Body, Channel, Scope>>;

    template <class... Refused, class Channel, class Body, ::foundation::brand::IsBrand Scope>
        requires(sizeof...(Refused) == 0) && PooledProducerChannel<Channel>
             && HandleFrameLeaves<Body, Scope, detail::producer_handle_of_t<Channel, Scope>> && LendDoorBody<Body>
             && ::foundation::core::ReachesNoOwnerOf<Body, Channel>
    friend auto with_producer(Channel& channel, ::foundation::effects::cap::Nondet nondet, Body&& body) noexcept
        -> ::foundation::core::scope_result_t<
            Scope, detail::lend_result_t<Body, detail::producer_body_result_t<Body, Channel, Scope>>>;

    template <class... Refused, class Token, class Body, ::foundation::brand::IsBrand Scope>
        requires(sizeof...(Refused) == 0) && LaneLendCanRefuse<Token>
             && HandleFrameLeaves<Body, Scope, detail::producer_handle_of_t<typename Token::channel_type, Scope>>
             && LendDoorBody<Body> && ::foundation::core::ReachesNoOwnerOf<Body, typename Token::channel_type>
    friend auto with_producer(::foundation::effects::cap::Nondet nondet, Token&& token, Body&& body) noexcept
        -> ::foundation::core::scope_result_t<
            Scope, detail::lane_lend_result_t<Token, Body, detail::lane_body_result_t<Body, Token, Scope>>>;

    template <class... Refused, class Token, class Body, ::foundation::brand::IsBrand Scope>
        requires(sizeof...(Refused) == 0) && LaneTokenByMove<Token> && (!LaneLendCanRefuse<Token>)
             && HandleFrameLeaves<Body, Scope, detail::producer_handle_of_t<typename Token::channel_type, Scope>>
             && ::foundation::core::ReachesNoOwnerOf<Body, typename Token::channel_type>
    friend auto with_producer(::foundation::effects::cap::Nondet nondet, Token&& token, Body&& body) noexcept
        -> ::foundation::core::scope_result_t<Scope, detail::lane_body_result_t<Body, Token, Scope>>;

    template <class... Refused, class Channel, class Body, ::foundation::brand::IsBrand Scope>
        requires(sizeof...(Refused) == 0) && (!PooledConsumerChannel<Channel>)
             && HandleFrameLeaves<Body, Scope, detail::consumer_handle_of_t<Channel, Scope>>
             && ::foundation::core::ReachesNoOwnerOf<Body, Channel>
    friend auto with_consumer(
        Channel& channel,
        ::foundation::permissions::Permission<typename Channel::consumer_tag, typename Channel::brand_type>&& token,
        Body&& body) noexcept
        -> ::foundation::core::scope_result_t<Scope, detail::consumer_body_result_t<Body, Channel, Scope>>;

    template <class... Refused, class Channel, class Body, ::foundation::brand::IsBrand Scope>
        requires(sizeof...(Refused) == 0) && PooledConsumerChannel<Channel>
             && HandleFrameLeaves<Body, Scope, detail::consumer_handle_of_t<Channel, Scope>> && LendDoorBody<Body>
             && ::foundation::core::ReachesNoOwnerOf<Body, Channel>
    friend auto with_consumer(Channel& channel, ::foundation::effects::cap::Nondet nondet, Body&& body) noexcept
        -> ::foundation::core::scope_result_t<
            Scope, detail::lend_result_t<Body, detail::consumer_body_result_t<Body, Channel, Scope>>>;

    template <class... Refused, class Channel, class Body, ::foundation::brand::IsBrand Scope>
        requires(sizeof...(Refused) == 0) && ChannelOfForm<Channel, ChannelForm::wire>
             && HandleFrameLeaves<Body, Scope, detail::producer_handle_of_t<Channel, Scope>,
                                  detail::consumer_handle_of_t<Channel, Scope>>
             && ::foundation::core::ReachesNoOwnerOf<Body, Channel>
    friend auto
    with_ends(Channel& channel,
              ::foundation::permissions::Permission<typename Channel::producer_tag, typename Channel::brand_type>&&
                  producer_token,
              ::foundation::permissions::Permission<typename Channel::consumer_tag, typename Channel::brand_type>&&
                  consumer_token,
              Body&& body) noexcept
        -> ::foundation::core::scope_result_t<Scope, detail::ends_body_result_t<Body, Channel, Scope>>;

public:
    ChannelFrameKey(ChannelFrameKey const&) = delete("a key of the frame doors lives in the frame of one door call");
    ChannelFrameKey& operator=(ChannelFrameKey const&) = delete("a key of the frame doors does not change");
    ~ChannelFrameKey() = default;
};

template <class Channel>
class LanesBuildKey;

// A channel of the lanes form that mint_lanes_channel builds: the lanes
// channel of this header, or a channel that holds one, such as the parked
// form of fixy/concurrent/ParkedChannel.h.  Its constructor takes the key of
// the mint and the producer root.
template <class Channel>
concept LanesChannelOfParts =
    ChannelOfForm<Channel, ChannelForm::lanes>
    && std::is_constructible_v<
        Channel, LanesBuildKey<Channel> const&,
        ::foundation::permissions::Permission<typename Channel::producer_tag, typename Channel::brand_type>&&>;

template <class Channel>
    requires LanesChannelOfParts<Channel>
class LanesChannelParts;

// The mint of a lanes channel and of the first set of its lane tokens (lane
// tokens).  The parts come back as a prvalue, so the channel does not move:
//     auto parts = mint_lanes_channel<Lanes>(std::move(producer_root));
//     auto [first, second, third] = parts.take_lanes().expect("the first take gives the first set");
//     with_consumer(parts.channel(), std::move(consumer_token), body);
template <class Channel>
    requires LanesChannelOfParts<Channel>
[[nodiscard]] auto
mint_lanes_channel(::foundation::permissions::Permission<typename Channel::producer_tag, typename Channel::brand_type>&&
                       producer_root) noexcept -> LanesChannelParts<Channel>;

// The key of the lanes constructor of Channel and of the first set of its
// lane tokens.  Its constructor is private, and mint_lanes_channel and the
// parts that the mint gives are its friends, so only the mint builds a lanes
// channel, and only its parts mint the first set, one time.  The key
// names its channel and conveys an authority, and no thread builds one from
// nothing, so it is a proof of its channel (the proof of a door of
// foundation/Transfer.h), and the door of the first set takes it.  A door
// takes the key by reference to const, and the key does not copy.  A channel
// that holds a lanes channel, such as the parked form, gets the key of its
// inner channel from its own key (inner).  The seal closes the byte routes to
// a key.
template <class Channel>
class[[= ::foundation::linear::authority{}]][[= ::foundation::transfer::not_shareable{}]] LanesBuildKey final {
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};

    constexpr LanesBuildKey() noexcept {}

    template <class Lanes>
        requires LanesChannelOfParts<Lanes>
    friend auto
    mint_lanes_channel(::foundation::permissions::Permission<typename Lanes::producer_tag, typename Lanes::brand_type>&&
                           producer_root) noexcept -> LanesChannelParts<Lanes>;
    template <class Lanes>
        requires LanesChannelOfParts<Lanes>
    friend class LanesChannelParts;
    template <class Outer>
    friend class LanesBuildKey;

public:
    LanesBuildKey(LanesBuildKey const&) = delete("a key of a lanes channel lives for one call of its mint");
    LanesBuildKey& operator=(LanesBuildKey const&) = delete("a key of a lanes channel does not change");
    ~LanesBuildKey() = default;

    // The key of the lanes channel that Channel holds as its inner channel,
    // for the constructor of Channel.  The result type is deduced, so a
    // channel with no inner channel names no key of one.
    [[nodiscard]] constexpr auto inner() const noexcept
        requires requires { typename Channel::inner_channel_type; }
    {
        return LanesBuildKey<typename Channel::inner_channel_type>{};
    }
};

// UserTag and Brand have no default.  A default tag would give every channel
// that omits it one set of Permission types.  The erased brand would let a
// token of every root site open the endpoints.  The lanes form names the
// count of its lanes after the brand, and each other form names none, so the
// type of a wire or a merge keeps its five arguments.
//
// The producer handles push and the consumer handle pops on their threads at
// the same time by design.  The ring keeps its indexes, and each index has
// the one writer that the role claims and the Permissions of the handles
// name.  Each member is private, and only the handles reach the ring, so the
// channel states synchronized{} (foundation/Transfer.h).
template <ChannelForm Form, ChannelValue T, std::size_t Capacity, typename UserTag,
          ::foundation::brand::IsFreshBrand Brand, LaneCount... Lanes>
    requires LanesFitForm<Form, Lanes...>
class[[= ::foundation::transfer::synchronized{}]] PermissionedChannel
    : public ::foundation::Pinned<PermissionedChannel<Form, T, Capacity, UserTag, Brand, Lanes...>> {
    using parts = detail::channel_form_parts<Form, T, Capacity, detail::lane_count_of_v<Lanes...>,
                                             channel_tag::Producer<Form, UserTag>, Brand, PermissionedChannel>;

    // True for a form whose producer side is a pool of shares.
    static constexpr bool is_pooled = Form != ChannelForm::wire;
    // True for a form whose consumer side is a pool of shares too: the pool.
    static constexpr bool is_consumer_pooled = Form == ChannelForm::pool;

public:
    using value_type = T;
    using user_tag = UserTag;
    using brand_type = Brand;
    using whole_tag = channel_tag::Whole<Form, UserTag>;
    using producer_tag = channel_tag::Producer<Form, UserTag>;
    using consumer_tag = channel_tag::Consumer<Form, UserTag>;
    using ring_type = typename parts::ring_type;
    // The lane of a producer handle of the lanes form.
    using lane_index = LaneIndex<detail::lane_count_of_v<Lanes...>>;
    // What a consumer handle holds: one share of the consumer pool of a pool
    // channel, and the linear consumer token of each other form.
    using consumer_hold =
        std::conditional_t<is_consumer_pooled, ::foundation::permissions::SharedPermissionGuard<consumer_tag, Brand>,
                           ::foundation::permissions::Permission<consumer_tag, Brand>>;

    // The form, which the net of a program reads: a wire, a merge agent on
    // the producer side, a fixed join of lanes, or a merge agent on each side.
    static constexpr ChannelForm channel_form = Form;
    // The items that the channel always has room for: the capacity of the ring,
    // or of each lane times the count of the lanes.  A wire can hold some items
    // more (most_items of fixy/concurrent/WireRing.h).
    static constexpr std::size_t channel_capacity = ring_type::channel_capacity;
    static constexpr LaneCount lane_count = detail::lane_count_of_v<Lanes...>;
    // The facts of the channel as a part that holds items (foundation/alloc/PlaceFacts.h).
    // A push that a full ring refuses leaves its item with the producer.
    [[nodiscard]] static consteval ::foundation::alloc::PlaceFacts place_facts() noexcept {
        return detail::place_facts_of_channel_<Form, ring_type, lane_count>();
    }
    static constexpr ::foundation::alloc::NoLoss no_loss = ::foundation::alloc::NoLoss::starter_keeps_content;
    using row_discipline = typename parts::channel_discipline;
    using row_payload = T;

    // The channel's identity is its address, since the ring's atomics depend
    // on a stable one.

private:
    // The pool of the consumer side and the slot of its root, which only a
    // pool channel has (the consumer side).  Each other form holds an empty
    // value.
    struct no_consumer_pool_ {};
    using consumer_pool_type =
        std::conditional_t<is_consumer_pooled, ::foundation::permissions::SharedPermissionPool<consumer_tag, Brand>,
                           no_consumer_pool_>;
    using consumer_root_slot =
        std::conditional_t<is_consumer_pooled, ::foundation::permissions::ExclusiveLease<consumer_tag, Brand>,
                           no_consumer_pool_>;

    // The parts that a producer of each form writes: the ring and the roster
    // of the producers.  A producer handle of a merge or a lanes channel binds
    // only this part.  For those two forms each part of it is Synchronized:
    // the ring by the leases or by the proofs of its lanes, and the roster by
    // its atomic cells.  So two producer handles write it at the same time
    // with no proof, and a producer handle reaches no other part of the
    // channel, such as the pool of its shares.  The identity names the
    // channel for the pipelines, through a pointer to const, which writes
    // nothing.
    class ProducerSide {
    public:
        explicit ProducerSide(PermissionedChannel const& channel) noexcept : identity_{__builtin_addressof(channel)} {}
        ProducerSide(ProducerSide const&) = delete("the producer side lives in its channel, whose address names it");
        ProducerSide& operator=(ProducerSide const&) = delete("the producer side lives in its channel");
        ~ProducerSide() = default;

        // The binding of a producer handle of a merge or a lanes channel.
        [[nodiscard]] ::foundation::ChannelBinding<ProducerSide> bind() noexcept
            requires(is_pooled)
        {
            return ::foundation::ChannelBinding<ProducerSide>{*this, ::foundation::BindingKey<ProducerSide>{}};
        }

        // The end of a producer handle of a merge or a lanes channel with its
        // share.  The last producer of a merge closes the channel.  A producer
        // of the lanes form ends its lane with the proof that the token of the
        // lane gave its handle (lane tokens).  A handle ends one time, so the
        // end is cold, and a stage that holds the handle keeps one call in
        // place of the loop of the roster.
        CRUCIBLE_COLD void end_producer(typename parts::lane&& lane) noexcept
            requires(is_pooled)
        {
            parts::end_producer(ring_, producers_, static_cast<typename parts::lane&&>(lane));
        }

        [[nodiscard]] ::foundation::ChannelIdentity<PermissionedChannel> identity() const noexcept { return identity_; }

    private:
        // The channel and its handles reach the parts.
        friend class PermissionedChannel;

        ring_type ring_;
        // The live producer handles of a wire or a merge.  A lanes channel
        // tells its end through the end words of its lanes.
        ProducerRoster producers_;
        ::foundation::ChannelIdentity<PermissionedChannel> const identity_;
    };

    // The binding of a producer handle: the producer side of a merge or a
    // lanes channel, and the whole channel of a wire, whose handle holds the
    // linear producer token.
    using producer_binding =
        ::foundation::ChannelBinding<std::conditional_t<is_pooled, ProducerSide, PermissionedChannel>>;
    // The binding of a consumer handle: the producer side of a pool, whose
    // consumers read its ring and its roster at the same time, and the whole
    // channel of each other form, whose handle holds the linear consumer token
    // and the claim of the consumer role.
    using consumer_binding =
        ::foundation::ChannelBinding<std::conditional_t<is_consumer_pooled, ProducerSide, PermissionedChannel>>;

public:
    // A wire channel starts with no handle.  The caller keeps both tokens.
    PermissionedChannel() noexcept
        requires(Form == ChannelForm::wire)
    = default;

    // The pool of a merge or a lanes channel parks the producer token of the
    // split root, and each producer handle holds one share of it.  No default
    // constructor builds such a channel with an empty pool.
    explicit PermissionedChannel(::foundation::permissions::Permission<producer_tag, Brand>&& producer_root) noexcept
        requires(Form == ChannelForm::merge)
        : producer_pool_{std::move(producer_root)} {}

    // The two pools of a pool channel park the producer token and the
    // consumer token of the split root.  Each producer handle holds one share
    // of the first, and each consumer handle one share of the second.
    PermissionedChannel(::foundation::permissions::Permission<producer_tag, Brand>&& producer_root,
                        ::foundation::permissions::Permission<consumer_tag, Brand>&& consumer_root) noexcept
        requires(Form == ChannelForm::pool)
        : producer_pool_{std::move(producer_root)}, consumer_pool_{std::move(consumer_root)} {}

    // A lanes channel comes only from mint_lanes_channel, which builds the
    // first set of its lane tokens beside it (lane tokens).  So no lanes
    // channel lives with no set, and no second first set exists.
    PermissionedChannel(LanesBuildKey<PermissionedChannel> const& /*key*/,
                        ::foundation::permissions::Permission<producer_tag, Brand>&& producer_root) noexcept
        requires(Form == ChannelForm::lanes)
        : producer_pool_{std::move(producer_root)} {}

    // The share that a producer handle of a merge or a lanes channel holds,
    // and the token of a producer handle of a wire.
    using producer_share = typename parts::producer_share;

    // The token of one lane of a lanes channel in one stream (lane tokens):
    // the linear authority of the one producer of that lane.  It holds the
    // channel and the proof of the lane.  Only the channel mints a token, one
    // for each lane of a stream: in the first set, which mint_lanes_channel
    // gives, and in the set that a drain gives after each lane ended.  The
    // producer door takes it by move, and the end of the handle ends the lane
    // and the token.  A token that ends with no producer ends its lane (the
    // destructor).  The class stands in each form, and only the lanes form
    // mints one.
    //
    // A move empties the source: the binding of the channel of the source
    // becomes empty (foundation/ChannelBinding.h).  The producer door reads
    // the channel of the token, and an empty token ends the process there, in
    // each build.  The rule use-after-move refuses a use of a moved local, and
    // the kind moved-use of the rule view-escape refuses a use after a move
    // through a callee that takes the token by lvalue reference, through a
    // closure, or through a second name.  Such a second use would open a second
    // producer of one lane, a race on the head of the lane.  The test is one
    // compare for each open of a producer, and no push or pop pays it.  The
    // binding refers to its channel, so the rule view-escape refuses a token
    // that a function gives back from a frame that owns the channel, and a
    // holder that keeps the token through a setter is a route that it does not
    // see.  The token holds
    // a binding and no Option of a Ref: the niche walk of such an Option reads
    // the channel, which is not complete while the token is.
    class [[nodiscard]][[= ::foundation::linear::linear{}]][[= ::foundation::linear::authority{}]]
                       [[= ::foundation::transfer::not_shareable{}]] LaneToken final {
        // The channel of the token, and no channel after a move.
        ::foundation::ChannelBinding<PermissionedChannel> channel_;
        // The proof of the lane, which the handle of the lane holds for its
        // life (the writers of fixy/concurrent/LaneRing.h).
        typename parts::lane_proof proof_;

        [[nodiscard]] LaneToken(PermissionedChannel& channel, lane_index lane) noexcept
            : channel_{channel, ::foundation::BindingKey<PermissionedChannel>{}},
              proof_{PermissionedChannel::prove_lane_(lane)} {}
        friend class PermissionedChannel;

        // The channel of the token, for the producer doors.  A token that a
        // move emptied ends the process (the move above).
        [[nodiscard]] PermissionedChannel& channel_of_() const noexcept {
            if (!channel_.is_bound()) [[unlikely]] {
                emptied_token_abort_();
            }
            return *channel_;
        }

        // The proof of the lane, for the handle of the lane.  The call ends
        // the token: it holds no channel after it, so its end ends no lane.
        [[nodiscard]] typename parts::lane_proof take_proof_() && noexcept {
            channel_.unbind();
            return static_cast<typename parts::lane_proof&&>(proof_);
        }

        [[noreturn]] CRUCIBLE_COLD static void emptied_token_abort_() noexcept {
            ::foundation::core::fatal("a producer door took a lane token that a move emptied, and a second producer of "
                                      "its lane would race with the first.  Give the door the token that the move "
                                      "filled.");
        }

    public:
        using channel_type = PermissionedChannel;

        LaneToken(LaneToken const&) = delete("a lane token is the authority of the one producer of its lane, and a "
                                             "copy would give a second producer");
        LaneToken& operator=(LaneToken const&) = delete("a lane token names one lane of one channel for its life");
        [[nodiscard]] LaneToken(LaneToken&&) noexcept = default;
        LaneToken& operator=(LaneToken&&) = delete("a lane token names one lane of one channel for its life");

        // The end of a token that opened no producer ends its lane, as a
        // producer that closes at once does: one release store of the end
        // word of the lane.  So a token that a caller drops, or that a refused
        // lend drops with the body that held it, leaves no lane open, and the
        // stream goes on with no stall.  The end notifies no one.  This
        // channel holds no event count: its consumer reads the end word at
        // its next receive, as it reads each end of a lane.  A consumer that
        // parks with receive_waiting parks on a count of its caller, and only
        // that caller can notify it, after a drop or a refused lend as after
        // a close.  The parked form, which holds its counts, gives its token
        // no such end.  A token that a move emptied, or that gave its proof
        // to a handle, holds no channel and ends nothing.
        ~LaneToken() {
            if (channel_.is_bound()) {
                channel_->side_.ring_.end_lane(static_cast<typename parts::lane_proof&&>(proof_));
            }
        }

        // The lane of the token.
        [[nodiscard]] constexpr lane_index lane() const noexcept { return proof_.lane(); }
    };
    using lane_token = LaneToken;

    // The first set of the lane tokens, one for each lane, for the parts of
    // mint_lanes_channel, which alone holds the key.
    [[nodiscard]] auto first_lane_tokens_(LanesBuildKey<PermissionedChannel> const& /*key*/) noexcept
        requires(Form == ChannelForm::lanes)
    {
        return mint_lane_tokens_();
    }

    class [[nodiscard]][[= ::foundation::linear::linear_when<Form == ChannelForm::wire>]] ProducerEnd {
        // The move clears the binding, so a moved-from handle cannot push: a
        // defaulted move of an empty Permission is a no-op, and a reference
        // or a plain pointer would let the source and the target both go on
        // using the one token or the one share.  A moved-from producer of a
        // merge would push with no pool share, during the window that
        // assumes every producer out.
        producer_binding ch_;
        [[no_unique_address]] typename parts::producer_share share_;
        // The position of the producer in its ring (the positions of
        // fixy/concurrent/SpscRing.h): the bare one of a wire, the one in the
        // lease of the lane of a merge, the one beside the proof of a lane of the
        // lanes form, and no value for a pool.  Each constructor builds it from
        // the ring, and nothing goes back to the ring at the end.
        [[no_unique_address]] typename parts::lane lane_;

        [[nodiscard]] constexpr ProducerEnd(PermissionedChannel& channel,
                                            typename parts::producer_share&& share) noexcept
            requires(Form == ChannelForm::wire)
            : ch_{channel, ::foundation::BindingKey<PermissionedChannel>{}},
              share_{std::move(share)},
              lane_{parts::open_producer(channel.side_.ring_, PermissionedChannel::prove_producer_())} {}
        [[nodiscard]] constexpr ProducerEnd(PermissionedChannel& channel,
                                            typename parts::producer_share&& share) noexcept
            requires(Form == ChannelForm::pool)
            : ch_{channel.side_.bind()}, share_{std::move(share)}, lane_{::foundation::core::index<0>()} {}
        [[nodiscard]] constexpr ProducerEnd(PermissionedChannel& channel, typename parts::producer_share&& share,
                                            typename parts::lane&& lane) noexcept
            requires(Form == ChannelForm::lanes || Form == ChannelForm::merge)
            : ch_{channel.side_.bind()}, share_{std::move(share)}, lane_{std::move(lane)} {}
        friend class PermissionedChannel;

        // The ring of the binding.  The three branches on is_pooled of this
        // end (here, in end_ and in channel_identity) read the target of the
        // binding, and not a body of the form: a wire binds its channel,
        // whose claim of the producer role its end gives back, and a pooled
        // producer binds only ProducerSide, which reaches no pool.  Each
        // body of the form is a static member of the parts.
        [[nodiscard, gnu::always_inline]] ring_type& ring_of_() const noexcept {
            if constexpr (is_pooled) {
                return ch_->ring_;
            } else {
                return ch_->side_.ring_;
            }
        }

        // The end of the producer of this handle (ProducerSide::end_producer).
        // A producer of the lanes form gives the proof of its lane to the end
        // of the lane.  The close unbinds the handle after the call, and the
        // destructor calls it only on a bound handle, so a handle ends its
        // producer one time.
        void end_() noexcept {
            if constexpr (is_pooled) {
                ch_->end_producer(static_cast<typename parts::lane&&>(lane_));
            } else {
                ch_->end_producer_(static_cast<typename parts::lane&&>(lane_));
            }
        }

    public:
        static constexpr std::size_t per_call_working_set = lines_plus_cell_working_set_v<parts::producer_lines, T>;
        using row_discipline = typename parts::producer_discipline;
        using row_payload = T;
        using brand_type = Brand;
        // The channel this handle acts on.  A pipeline joins two stages only
        // when the producer of one and the consumer of the next name the same
        // channel, and at the mint, the same channel instance.
        using channel_type = PermissionedChannel;
        static constexpr ChannelForm channel_form = Form;
        // The capacity of the channel.  A check of the waits reads it from the
        // type of the handle, as from the type of the channel.
        static constexpr std::size_t channel_capacity = ring_type::channel_capacity;

        ProducerEnd(const ProducerEnd&) =
            delete("ProducerEnd owns the producer token or one pool share — copy would duplicate it");
        ProducerEnd& operator=(const ProducerEnd&) =
            delete("ProducerEnd owns the producer token or one pool share — assignment would overwrite it");
        [[nodiscard]] constexpr ProducerEnd(ProducerEnd&&) noexcept = default;
        ProducerEnd& operator=(ProducerEnd&&) = delete(
            "ProducerEnd binds to ONE channel for life — rebinding would orphan the original token "
            "and silently allow a second producer to coexist");

        // A moved-from handle holds no role, so only the bound one ends a
        // producer of the stream.  The last one closes the channel, and a
        // producer of the lanes form ends its lane.  The token or the share
        // ends with the handle, after this body, so no item of this producer
        // comes after the end.
        ~ProducerEnd() {
            if (ch_.is_bound()) end_();
        }

        // The release door of a wire producer.  The handle gives the producer
        // role back to the channel and the token back to the caller, and it is
        // unbound after the call.  The token can open a producer handle again,
        // so the channel stays open.
        [[nodiscard]] ::foundation::permissions::Permission<producer_tag, Brand> release() && noexcept
            requires(Form == ChannelForm::wire)
        {
            ch_->release_producer_();
            ch_.unbind();
            return std::move(share_);
        }

        // The close door.  The handle ends its producer of the stream before
        // the end of its scope, so a reader of the code sees where the stream
        // ends, and it is unbound after the call.  The last producer handle
        // closes the channel, and a producer of the lanes form ends its lane.
        // The token of a wire ends here, and the share of a merge or of a lane
        // goes back to its pool here.
        void close() && noexcept {
            end_();
            ch_.unbind();
            parts::end_share(std::move(share_));
        }

        // The value comes by reference to const, which is the shape of a
        // producer pole in fixy/concurrent/HandleTraits.h.  A value parameter
        // hides the pole, and no stage can then feed the channel.  The handle
        // of a wire holds the linear producer token and the claim of its
        // role, so the channel gives it the proof of the one producer of the
        // ring (the proven form of fixy/concurrent/SpscRing.h).  A producer of
        // the lanes form pushes with the proof of its lane.
        [[nodiscard]] CRUCIBLE_HOT bool try_push(T const& item) noexcept {
            return parts::push(ring_of_(), PermissionedChannel::prove_producer_(), lane_, item);
        }

        // Pushes the first items of rest that the free cells hold, and drops
        // them from rest (the batches).  It gives the count of the pushed
        // items, and 0 when the ring, or the lane of this producer of a merge,
        // is full.  A push of rest again then sends no item two times.  rest
        // is a variable of the caller, so a temporary View, whose rest no
        // caller could read, does not compile.  The items are visible to the
        // consumer at one publish.  Complexity: linear in the pushed items.
        [[nodiscard, gnu::hot]] std::size_t try_push_batch(::foundation::core::View<T const>& rest) noexcept
            requires(Form == ChannelForm::wire || Form == ChannelForm::merge)
        {
            return parts::push_batch(ring_of_(), PermissionedChannel::prove_producer_(), lane_, rest);
        }

        // The lane of this producer of the lanes form, or the lane that this
        // producer of a merge claimed.
        [[nodiscard]] constexpr lane_index lane() const noexcept
            requires(Form == ChannelForm::lanes || Form == ChannelForm::merge)
        {
            return lane_.lane();
        }

        // Snapshots.  Sound for telemetry and for deciding whether to keep
        // retrying, never for a correctness invariant.  Each takes the bare
        // tag of Nondet, as the snapshot of the ring does.
        [[nodiscard]] bool empty_approx(::foundation::effects::cap::Nondet nondet) const noexcept {
            return ring_of_().empty_approx(nondet);
        }
        [[nodiscard]] std::size_t size_approx(::foundation::effects::cap::Nondet nondet) const noexcept {
            return ring_of_().size_approx(nondet);
        }
        [[nodiscard]] static constexpr std::size_t capacity() noexcept { return channel_capacity; }

        [[nodiscard]] constexpr ::foundation::ChannelIdentity<PermissionedChannel> channel_identity() const noexcept {
            if constexpr (is_pooled) {
                return ch_.is_bound() ? ch_->identity() : ::foundation::ChannelIdentity<PermissionedChannel>{};
            } else {
                return ch_.identity();
            }
        }
    };

    // The consumer end of each form but the pool holds the linear consumer
    // token and the claim of the consumer role, so it is linear.  A consumer
    // end of a pool holds one share of the consumer pool, and its end gives
    // the share back, as a producer end of a merge does.
    class [[nodiscard]][[= ::foundation::linear::linear_when<Form != ChannelForm::pool>]] ConsumerEnd
        : public detail::consumer_pops<Form, T, ConsumerEnd>,
          public detail::consumer_waits<Form, T, ConsumerEnd>,
          public detail::consumer_lane_doors<Form, T, ConsumerEnd, lane_index> {
        // A binding that the move clears, for the same reason as in
        // ProducerEnd.
        consumer_binding ch_;
        [[no_unique_address]] consumer_hold perm_;
        // The position of the consumer of a wire (the positions of
        // fixy/concurrent/SpscRing.h), and no value in another form.
        [[no_unique_address]] typename parts::consumer_position position_;

        [[nodiscard]] constexpr ConsumerEnd(PermissionedChannel& channel, consumer_hold&& perm) noexcept
            requires(!is_consumer_pooled)
            : ch_{channel, ::foundation::BindingKey<PermissionedChannel>{}},
              perm_{std::move(perm)},
              position_{parts::open_consumer(channel.side_.ring_, PermissionedChannel::prove_consumer_())} {}
        [[nodiscard]] constexpr ConsumerEnd(PermissionedChannel& channel, consumer_hold&& perm) noexcept
            requires(is_consumer_pooled)
            : ch_{channel.side_.bind()}, perm_{std::move(perm)}, position_{} {}
        friend class PermissionedChannel;
        friend class detail::consumer_pops<Form, T, ConsumerEnd>;
        friend class detail::consumer_waits<Form, T, ConsumerEnd>;
        friend class detail::consumer_lane_doors<Form, T, ConsumerEnd, lane_index>;

        // The ring and the roster of the binding.  A consumer of each form but
        // the pool binds its channel, whose claim of the consumer role its
        // end gives back.  A consumer of a pool binds only ProducerSide, whose
        // parts are each Synchronized, as a producer of a pooled form does:
        // many consumers read it at the same time with no proof, and none
        // reaches the pools of the channel.
        [[nodiscard, gnu::always_inline]] ProducerSide& side_of_() const noexcept {
            if constexpr (is_consumer_pooled) {
                return *ch_;
            } else {
                return ch_->side_;
            }
        }

        // Ends the position, and then gives the role of the consumer back.  The
        // release of the claim orders the last publish of the position before the
        // open of the next consumer.
        [[gnu::always_inline]] void give_role_back_() noexcept
            requires(!is_consumer_pooled)
        {
            parts::end_consumer(ch_->side_.ring_, PermissionedChannel::prove_consumer_(), std::move(position_));
            ch_->consumer_claim_.release();
        }

        // The bodies of the pops of detail::consumer_pops.  The pack holds
        // the tag of Nondet for a merge and a pool and no value for a wire or
        // a lanes channel.  The handle of a wire holds the linear consumer
        // token and the claim of its role, so a wire pops with the proof of
        // the one consumer of the ring.  The ring of lanes tells the end of its
        // stream itself.  A consumer of a pool claims each pop on the tail of
        // its ring.
        template <typename... PopTag>
        [[nodiscard, gnu::always_inline]] ::foundation::core::Option<T> pop_(PopTag... tag) noexcept {
            return parts::pop(side_of_().ring_, PermissionedChannel::prove_consumer_(), position_, tag...);
        }

        template <typename... PopTag>
        [[nodiscard, gnu::always_inline]] Received<T> receive_(PopTag... tag) noexcept {
            ProducerSide& side = side_of_();
            return parts::receive(side.ring_, side.producers_, PermissionedChannel::prove_consumer_(), position_,
                                  tag...);
        }

        // The body of the batch receive of a wire and of a merge
        // (detail::consumer_pops), with the proof of the one consumer.
        template <class Body, typename... PopTag>
            requires(Form == ChannelForm::wire || Form == ChannelForm::merge)
        [[nodiscard, gnu::always_inline]] Received<std::size_t> receive_batch_(Body&& body, PopTag... tag) noexcept {
            ProducerSide& side = side_of_();
            return parts::receive_batch(side.ring_, side.producers_, PermissionedChannel::prove_consumer_(), position_,
                                        static_cast<Body&&>(body), tag...);
        }

        // The ring and the proof of the one consumer, for the doors of the
        // lanes form (detail::consumer_lane_doors).
        [[nodiscard, gnu::always_inline]] ring_type& lane_ring_() const noexcept { return side_of_().ring_; }
        [[nodiscard]] static constexpr auto prove_lane_consumer_() noexcept {
            return PermissionedChannel::prove_consumer_();
        }

        // The body of the receive of a merge that calls freed with each lane
        // whose tail it published (detail::consumer_lane_doors).
        template <class Freed>
        [[nodiscard, gnu::always_inline]] Received<T> receive_freeing_(::foundation::effects::cap::Nondet nondet,
                                                                       Freed& freed) noexcept
            requires(Form == ChannelForm::merge)
        {
            ProducerSide& side = side_of_();
            return parts::receive_freeing(side.ring_, side.producers_, PermissionedChannel::prove_consumer_(), nondet,
                                          freed);
        }

    public:
        static constexpr std::size_t per_call_working_set = lines_plus_cell_working_set_v<parts::consumer_lines, T>;
        using row_discipline = typename parts::consumer_discipline;
        using row_payload = T;
        using brand_type = Brand;
        using channel_type = PermissionedChannel;
        static constexpr ChannelForm channel_form = Form;
        static constexpr std::size_t channel_capacity = ring_type::channel_capacity;

        ConsumerEnd(const ConsumerEnd&) =
            delete("ConsumerEnd owns the Consumer Permission — copy would duplicate the linear token");
        ConsumerEnd& operator=(const ConsumerEnd&) =
            delete("ConsumerEnd owns the Consumer Permission — assignment would overwrite the linear token");
        [[nodiscard]] constexpr ConsumerEnd(ConsumerEnd&&) noexcept = default;
        ConsumerEnd& operator=(ConsumerEnd&&) = delete(
            "ConsumerEnd binds to ONE channel for life — rebinding would orphan the original Permission "
            "and silently allow a second consumer to coexist, and the pop of each ring has one consumer");

        // A moved-from handle holds no claim, so only the bound one gives the
        // role back.  A consumer of a pool holds no claim: the end of its
        // share gives the share back to the pool.
        ~ConsumerEnd() {
            if constexpr (!is_consumer_pooled) {
                if (ch_.is_bound()) give_role_back_();
            }
        }

        // The release door.  The handle gives the consumer role back to the
        // channel and the token back to the caller, and it is unbound after
        // the call.  The token can open a consumer handle again.  A consumer of
        // a pool holds a share and no token, so it has no release door.
        [[nodiscard]] ::foundation::permissions::Permission<consumer_tag, Brand> release() && noexcept
            requires(!is_consumer_pooled)
        {
            give_role_back_();
            ch_.unbind();
            return std::move(perm_);
        }

        [[nodiscard]] bool empty_approx(::foundation::effects::cap::Nondet nondet) const noexcept {
            return side_of_().ring_.empty_approx(nondet);
        }
        [[nodiscard]] std::size_t size_approx(::foundation::effects::cap::Nondet nondet) const noexcept {
            return side_of_().ring_.size_approx(nondet);
        }
        [[nodiscard]] static constexpr std::size_t capacity() noexcept { return channel_capacity; }

        // True when the last producer handle ended and no handle opened the
        // channel after it, or when each lane of a lanes channel ended, with
        // acquire order.  A consumer that parks reads it with the ring after
        // its mark, so a close that came before the mark and its wake ends the
        // park.
        [[nodiscard]] bool is_closed() const noexcept {
            ProducerSide const& side = side_of_();
            return parts::is_closed(side.ring_, side.producers_);
        }

        [[nodiscard]] constexpr ::foundation::ChannelIdentity<PermissionedChannel> channel_identity() const noexcept {
            if constexpr (is_consumer_pooled) {
                return ch_.is_bound() ? ch_->identity() : ::foundation::ChannelIdentity<PermissionedChannel>{};
            } else {
                return ch_.identity();
            }
        }
    };

    // The handles that the frame doors give a body on the scope brand Scope
    // (the frame doors).
    template <::foundation::brand::IsBrand Scope>
    using producer_handle = ProducerHandle<PermissionedChannel, Scope>;
    template <::foundation::brand::IsBrand Scope>
    using consumer_handle = ConsumerHandle<PermissionedChannel, Scope>;

    // The claim doors of the ends.  Each takes the key of the frame doors, so
    // only a frame door opens an end, and the end lives in a handle of the
    // frame.

    // The producer door of a wire channel.  It takes the claim of the
    // producer role first, so a second live producer handle ends the process
    // here.  A producer handle opens the channel.
    [[nodiscard]] ProducerEnd producer(ChannelFrameKey const& /*key*/,
                                       ::foundation::permissions::Permission<producer_tag, Brand>&& perm) noexcept
        requires(Form == ChannelForm::wire)
    {
        producer_claim_.take("two live producer handles of one wire channel. One call site minted the root of the "
                             "channel two times.");
        side_.producers_.add_producer();
        return ProducerEnd{*this, std::move(perm)};
    }

    // The producer door of a pool channel.  It lends a pool share, and it
    // refuses while the producer root is out of the pool.  Several producer
    // handles coexist, which is the point of the fractional side.  A lent
    // handle opens the channel.
    //
    // A claim door (the doors of a synchronized class of foundation/
    // Transfer.h): one lend of the pool makes the share, and the handle holds
    // it.  After the lend the door writes only the count of the producers, an
    // atomic cell, and the handle.  Another thread
    // deposits the producer root at a time that the schedule decides, so the
    // door takes the tag of Nondet.  The producer tag has an empty row, so the
    // tag stands for a context, and a row on the tag stops the lend here.
    [[nodiscard]] ::foundation::core::Option<ProducerEnd> producer(ChannelFrameKey const& /*key*/,
                                                                   ::foundation::effects::cap::Nondet nondet) noexcept
        requires(Form == ChannelForm::pool)
    {
        CRUCIBLE_TRY(lent, producer_pool_.lend(nondet));
        side_.producers_.add_producer();
        return ::foundation::core::Option<ProducerEnd>::some(ProducerEnd{*this, std::move(lent)});
    }

    // The producer door of a merge channel.  It lends a pool share, and then
    // it claims a free lane of the ring (the lanes of fixy/concurrent/
    // MergeRing.h).  It gives no value for two reasons, which mean the same
    // to a caller, no seat for one more producer:
    //   - the producer root is out of the pool, as for a pool channel, or
    //   - each lane is claimed, so lane_count producer handles live.
    // A refused claim gives the share back to the pool.  Several producer
    // handles coexist, each on a lane of its own, and a lent handle opens the
    // channel.
    //
    // The lane of a producer comes from the race of the claims: the claim
    // takes the first free lane at the time that the schedule gives.  So the
    // order of the items across lanes is Nondet, and the pops take the tag of
    // Nondet.  The items of one lane come in the order of their pushes, across
    // the producers of the lane.
    //
    // A claim door (the doors of a synchronized class of foundation/
    // Transfer.h): one lend of the pool makes the share, and one claim of the
    // set of the lanes makes the lease, and the handle holds both.  After them
    // the door writes only the count of the producers, an atomic cell, and the
    // handle.  The lend and the claim read the schedule, so the door takes the
    // tag of Nondet.
    [[nodiscard]] ::foundation::core::Option<ProducerEnd> producer(ChannelFrameKey const& /*key*/,
                                                                   ::foundation::effects::cap::Nondet nondet) noexcept
        requires(Form == ChannelForm::merge)
    {
        CRUCIBLE_TRY(lent, producer_pool_.lend(nondet));
        ::foundation::core::Option<typename parts::lane> lease = side_.ring_.claim_lane(nondet);
        if (lease.is_none()) [[unlikely]] {
            parts::end_share(std::move(lent));
            return ::foundation::core::none;
        }
        side_.producers_.add_producer();
        return ::foundation::core::Option<ProducerEnd>::some(
            ProducerEnd{*this, std::move(lent), std::move(lease).expect("the test above found a free lane")});
    }

    // The lend of the producer door of a lanes channel: a pool share of the
    // channel of the token for the producer of its lane, or no value while
    // the producer root is out of the pool (lane tokens).  The door reads the
    // channel from the token, so a token opens only its own channel, and a
    // token that a move emptied ends the process here.  The token stays with
    // the caller, so a refusal gives it back.
    //
    // A claim door (the doors of a synchronized class of foundation/
    // Transfer.h): one lend of the pool makes the share.  The
    // lend reads the schedule, as the lend of a merge does, so the door takes
    // the tag of Nondet.
    [[nodiscard]] static ::foundation::core::Option<producer_share>
    lend_producer(ChannelFrameKey const& /*key*/, ::foundation::effects::cap::Nondet nondet,
                  LaneToken const& token) noexcept
        requires(Form == ChannelForm::lanes)
    {
        return token.channel_of_().producer_pool_.lend(nondet);
    }

    // The producer door of a lanes channel, after the lend: the end of the
    // producer of the lane of the token, on the channel of the token, with
    // the share of the lend.  The token gives the end the proof of its lane
    // and ends here.  The token is the one producer of its lane in its
    // stream, so the door takes no claim and reads no end of the lane.
    [[nodiscard]] static ProducerEnd producer(ChannelFrameKey const& /*key*/, producer_share&& share,
                                              LaneToken&& token) noexcept
        requires(Form == ChannelForm::lanes)
    {
        PermissionedChannel& channel = token.channel_of_();
        return ProducerEnd{channel, std::move(share),
                           channel.side_.ring_.open_lane(static_cast<LaneToken&&>(token).take_proof_())};
    }

    // Takes the claim of the consumer role first, so a second live consumer
    // handle ends the process here.
    [[nodiscard]] ConsumerEnd consumer(ChannelFrameKey const& /*key*/,
                                       ::foundation::permissions::Permission<consumer_tag, Brand>&& perm) noexcept
        requires(!is_consumer_pooled)
    {
        consumer_claim_.take("two live consumer handles of one channel. One call site minted the root of the "
                             "channel two times.");
        return ConsumerEnd{*this, std::move(perm)};
    }

    // The consumer door of a pool channel.  It lends a share of the consumer
    // pool, and it refuses while the consumer root is out of that pool, which
    // only a drain or a recombined access takes it out for.  Several consumer
    // handles coexist, which is the point of the fractional side.  A claim
    // door: one lend of the pool makes the share, and the handle
    // holds it.  The lend reads the schedule, so the door takes the tag of
    // Nondet.
    [[nodiscard]] ::foundation::core::Option<ConsumerEnd> consumer(ChannelFrameKey const& /*key*/,
                                                                   ::foundation::effects::cap::Nondet nondet) noexcept
        requires(is_consumer_pooled)
    {
        CRUCIBLE_TRY(lent, consumer_pool_.lend(nondet));
        return ::foundation::core::Option<ConsumerEnd>::some(ConsumerEnd{*this, std::move(lent)});
    }

    // The token of the recombined access of the channel on a merge or a lanes
    // channel: a closed proof that no code mints.  Its one constructor is
    // private and it names no friend, so no value of it exists, and the
    // access door of the channel takes no call on a pooled form.  The access
    // of a pooled form is a door of the lease of its producer root
    // (ProducerLease), which holds this channel.  A whole permission of a
    // pooled form names no pool, so a whole of a second root of one call site
    // would open the access with no lease.  The class conveys authority and
    // does not copy, so the door check of foundation/Transfer.h reads it as a
    // proof of the channel, and one access door serves each form.
    class[[= ::foundation::linear::authority{}]][[= ::foundation::transfer::not_shareable{}]] UnmintedWhole final {
        constexpr UnmintedWhole() noexcept = default;

    public:
        UnmintedWhole(UnmintedWhole const&) = delete("no code mints the whole of a pooled channel, and none copies it");
        UnmintedWhole& operator=(UnmintedWhole const&) = delete("no code mints the whole of a pooled channel");
        UnmintedWhole(UnmintedWhole&&) noexcept = default;
        UnmintedWhole& operator=(UnmintedWhole&&) = delete("no code mints the whole of a pooled channel");
        ~UnmintedWhole() = default;
    };

    // The token of the access door of the channel: the whole permission of a
    // wire, and the closed proof that no code mints on a pooled form.
    using recombined_token =
        std::conditional_t<is_pooled, UnmintedWhole, ::foundation::permissions::Permission<whole_tag, Brand>>;

    // The ring of a recombined access (with_recombined_access).  The access
    // holds its token and the claim of each role while the body runs, so the
    // holder of the ring holds each role of the channel, and the ring gives
    // the push of each form.  Each push makes the proof of its writer here:
    // the proof of the producer of a wire, and the proof of a lane of a lanes
    // channel for one push.  A push of a merge claims a lane for the push.  The
    // ring is a proof of the channel (the proof of a door of
    // foundation/Transfer.h): only the access builds it, it belongs to the
    // thread of the access, and it does not copy or move, so it lives only in
    // the frame of the access.
    class [[nodiscard]][[= ::foundation::transfer::thread_bound{}]][[= ::foundation::transfer::not_shareable{}]]
        RecombinedRing {
        PermissionedChannel& channel_;
        // The seal refuses each byte route, such as std::bit_cast, so no bytes
        // become a ring of an access.
        [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};

        explicit RecombinedRing(PermissionedChannel& channel) noexcept : channel_{channel} {}
        friend class PermissionedChannel;

    public:
        RecombinedRing(RecombinedRing const&) =
            delete("the ring of a recombined access lives in the frame of the access");
        RecombinedRing(RecombinedRing&&) = delete("the ring of a recombined access lives in the frame of the access");
        RecombinedRing& operator=(RecombinedRing const&) = delete("the ring of a recombined access does not copy");
        RecombinedRing& operator=(RecombinedRing&&) = delete("the ring of a recombined access does not move");
        ~RecombinedRing() = default;

        // Pushes item, or gives false when the ring is full.
        [[nodiscard]] bool try_push(T const& item) noexcept
            requires(Form != ChannelForm::lanes && Form != ChannelForm::merge)
        {
            typename parts::lane lane =
                parts::open_producer(channel_.side_.ring_, PermissionedChannel::prove_producer_());
            return parts::push(channel_.side_.ring_, PermissionedChannel::prove_producer_(), lane, item);
        }

        // Pushes item into a lane of a merge, or gives false when that lane is
        // full.  The access holds the lease of the producer root, which the
        // pool gave with no producer handle out, so each lane is free: the
        // claim takes a lane for the push, and the lane goes back after it.
        // The claim reads the set of the lanes, so the push takes the tag of
        // Nondet.
        [[nodiscard]] bool try_push(::foundation::effects::cap::Nondet nondet, T const& item) noexcept
            requires(Form == ChannelForm::merge)
        {
            typename parts::lane lease =
                channel_.side_.ring_.claim_lane(nondet).expect("a recombined access holds each lane of the ring");
            bool const is_pushed =
                parts::push(channel_.side_.ring_, PermissionedChannel::prove_producer_(), lease, item);
            static_cast<typename parts::lane&&>(lease).release();
            return is_pushed;
        }

        // Pushes item into LANE, or gives false when the lane is full.  The
        // proof of the lane lasts for the push.  The access holds the lease of
        // the producer root, which the pool gave with no producer handle out
        // and lends no share while it is out, so no producer of the lane runs
        // during the push.
        [[nodiscard]] bool try_push(lane_index lane, T const& item) noexcept
            requires(Form == ChannelForm::lanes)
        {
            typename parts::lane producer = channel_.side_.ring_.open_lane(PermissionedChannel::prove_lane_(lane));
            return parts::push(channel_.side_.ring_, PermissionedChannel::prove_producer_(), producer, item);
        }

        [[nodiscard]] std::size_t size_approx(::foundation::effects::cap::Nondet nondet) const noexcept {
            return channel_.side_.ring_.size_approx(nondet);
        }
    };

    // Scoped exclusive access to the ring of a wire.  The whole permission is
    // the type-level proof that no handle of its root is alive.  The access of
    // a merge or a lanes channel is a door of the lease of its producer root
    // (ProducerLease), and its whole is a proof that no code mints
    // (UnmintedWhole), so this door takes no call on a pooled form.  The
    // whole comes back, so the caller can split it again.  The access borrows
    // its body, so the body holds no linear value (HoldsNoLinearValue of
    // foundation/Linear.h).  The ring of the access is a local of the access,
    // and the claims end with it, so the body stores no borrow outside the
    // access (StoresNoBorrowOutside of foundation/core/CaptureStore.h).  The
    // two are the gates of a body (FrameGates of foundation/core/DoorGates.h).
    // The access and the drain have no deleted twin: the channel states
    // synchronized{}, and the door check of foundation/Transfer.h finds no
    // specialization of a deleted member template for its probe body, so it
    // would refuse the channel.  For the same reason the door states no
    // constraint on the form: the check stops the build on a template whose
    // constraint is false on a form.  A body that the gates refuse meets the
    // failed constraint, which names the gate.
    template <typename Body>
        requires RecombinedAccessBody<Body, RecombinedRing> && ::foundation::core::FrameGates<Body>
    [[nodiscard]] recombined_token
    with_recombined_access(recombined_token&& token,
                           Body&& body) noexcept(::foundation::linear::LentNothrowCall<Body, RecombinedRing&>) {
        recombined_access_(std::forward<Body>(body));
        return std::move(token);
    }

    // The claim of a drain: the claim of each role of this channel, with the
    // drain as its door.  The claim is a proof of the channel (the proof of a
    // door of foundation/Transfer.h), so the check of synchronized{} admits
    // that door.  The constructor takes the two claims, so a live handle of a role ends
    // the process there, and no handle starts while the claim lives.  Its end
    // gives the two claims back.  The claim belongs to the thread that took
    // it, and no two threads read it, so it states thread_bound{} and
    // not_shareable{}.  The constructor is private, and the claim door
    // claim_drain of a wire and the door claim_drain of the lease of a pooled
    // form are its callers, so no thread builds a claim past the two claims
    // (the build of a token of foundation/Transfer.h).  The claim of a merge
    // or a lanes channel comes from the lease of its producer root
    // (ProducerLease).  A holder of a pooled channel with no tag, such as a
    // destructor, takes the lease with claim_producer_root_at_rest.
    // The claim holds a Ref of its channel, so the rule view-escape refuses a
    // claim that a function gives back from a frame that owns the channel.
    class [[nodiscard]][[= ::foundation::transfer::thread_bound{}]][[= ::foundation::transfer::not_shareable{}]]
                       [[= ::foundation::linear::scope_end_door{}]] DrainClaim {
        friend class PermissionedChannel;

        explicit DrainClaim(PermissionedChannel& channel) noexcept
            : channel_{::foundation::core::to(channel)}, consumer_root_{channel.take_drain_sides_()} {}

    public:
        DrainClaim(DrainClaim const&) = delete("a drain claim holds the claims of one channel, and a copy is a second");
        DrainClaim& operator=(DrainClaim const&) = delete("a drain claim holds the claims of one channel");
        DrainClaim(DrainClaim&&) = delete("a drain claim gives its claims back at its one end");
        DrainClaim& operator=(DrainClaim&&) = delete("a drain claim gives its claims back at its one end");

        ~DrainClaim() {
            channel_->release_consumer_side_(std::move(consumer_root_));
            channel_->producer_claim_.release();
        }

        // Gives each item that the ring of the channel of this claim still
        // holds to drop, the oldest first.  The claim holds the claims of the
        // two roles, and the claim of a pooled form came from the lease of its
        // producer root.  So no handle of a role lives, and no handle starts
        // while the drain runs.  The drain is a door of the claim, which holds
        // its channel, so no drain takes the claim of another channel.  Each
        // producer handle of a merge published the head of its lane after each
        // of its items before its end, and the upgrade that gave the lease read
        // that end with acquire order, so the drain finds each item.  The order
        // of the items of a merge reads the merge, so its drop holds no state,
        // as the drain of the merge ring asks.  The drain of a lanes channel gives
        // the items in the order of the turn, so its drop can hold state.
        // Then it reads the end word of each lane, the read that try_receive
        // gives StreamEnded from (the drain of fixy/concurrent/
        // LaneRing.h).  When each lane ended, each token of the stream ended
        // with its lane, so the drain opens each lane for a new stream and
        // gives a new set of lane tokens.  While a lane is open, its token
        // lives, so the drain gives no set: the stream goes on, each open lane
        // stays in the turn, and each ended lane stays out (lane tokens).  The
        // drain of a wire and of a merge gives nothing.  An owner of items
        // that end only through a door, such as the cells of a Box channel,
        // calls it at its own end.  The drain borrows its drop and calls it
        // for each item, so the drop holds no linear value
        // (HoldsNoLinearValue of foundation/Linear.h).  Each item is a
        // temporary of the door, so a drop that takes it by reference stores
        // no borrow outside the call (LentArmStoresNoBorrow of
        // foundation/core/Choice.h).  The result type is deduced, so no
        // declaration of the channel names a set of its tokens.  The new set
        // names only the channel, so it lives past the end of the claim and
        // past the deposit of the lease.  Complexity: linear in the count of
        // the items.
        template <typename Drop>
            requires ChannelDrainDrop<Drop, T, Form> && ::foundation::linear::HoldsNoLinearValue<Drop>
                  && ::foundation::core::LentArmStoresNoBorrow<Drop, T>
        auto drain(Drop&& drop) noexcept {
            ::foundation::linear::lend_kept(drop);
            return channel_->drain_(std::forward<Drop>(drop));
        }

    private:
        ::foundation::core::Ref<PermissionedChannel, ::foundation::core::stated_brand_t<Brand>> channel_;
        // The consumer root of a pool, out of its pool while the claim lives
        // (the consumer side), and an empty value in each other form.  The
        // end of the claim deposits it.
        [[no_unique_address]] consumer_root_slot consumer_root_;
    };

    // Takes the claim of each role of a wire for a drain.  A live handle of a
    // role, a recombined access or a second drain claim ends the process
    // here.  A claim door: its result is the claim, which the two atomic
    // exchanges of the claims make, and only the thread that holds the claim
    // drains until the claim ends (the doors of a synchronized class of
    // foundation/Transfer.h).
    [[nodiscard]] DrainClaim claim_drain() noexcept
        requires(Form == ChannelForm::wire)
    {
        return DrainClaim{*this};
    }

    // The producer root of a merge or a lanes channel while it is out of the
    // pool of the channel: the lease of the pool (the lease of foundation/
    // permissions/SharedPermission.h) and a binding of this channel.  While
    // the root is out, the pool lends no share, so no producer handle lives
    // and no push lands.  The lease is the one door of the doors that need
    // that fact: the claim of a drain, the recombined access and the deposit
    // of the root.  It holds its channel, so no door takes a lease of another
    // channel of the same type, and no identity compare stays.  Only the
    // channel builds a lease, from the lease of its own pool
    // (try_withdraw_producer_root and claim_producer_root_at_rest).  The class
    // stands in each form, and only a pooled form builds one.
    //
    // A lease is linear, as the lease of its pool is: the deposit consumes it.
    // A move empties the source: its binding of the channel becomes empty
    // (foundation/ChannelBinding.h), and each door of an emptied lease ends
    // the process in each build.  The rule use-after-move refuses a use of a
    // moved local, and the kind moved-use of the rule view-escape refuses a use
    // after a move through a callee that takes the lease by lvalue reference,
    // through a closure, or through a second name.  The binding refers to its
    // channel, so the rule view-escape refuses a lease that a function gives
    // back from a frame that owns the channel.  A holder that keeps the lease
    // through a setter is a route that it does not see.
    class [[nodiscard]][[= ::foundation::linear::linear{}]][[= ::foundation::linear::authority{}]]
                       [[= ::foundation::transfer::not_shareable{}]] ProducerLease final {
        // The exclusive of the pool of the channel, out of the pool.
        ::foundation::permissions::ExclusiveLease<producer_tag, Brand> root_;
        // The channel of the lease, and no channel after a move.
        ::foundation::ChannelBinding<PermissionedChannel> channel_;

        [[nodiscard]] ProducerLease(PermissionedChannel& channel,
                                    ::foundation::permissions::ExclusiveLease<producer_tag, Brand>&& root) noexcept
            : root_{std::move(root)}, channel_{channel, ::foundation::BindingKey<PermissionedChannel>{}} {}
        friend class PermissionedChannel;

        // The channel of the lease, for each door.  A lease that a move
        // emptied ends the process (the move above).
        [[nodiscard]] PermissionedChannel& channel_of_() const noexcept {
            if (!channel_.is_bound()) [[unlikely]] {
                emptied_lease_abort_();
            }
            return *channel_;
        }

        [[noreturn]] CRUCIBLE_COLD static void emptied_lease_abort_() noexcept {
            ::foundation::core::fatal("a door of a producer lease that a move emptied.  The lease that the move "
                                      "filled holds the root of the channel: give the door that lease.");
        }

    public:
        using channel_type = PermissionedChannel;

        ProducerLease(ProducerLease const&) =
            delete("a lease is the one producer root of its channel out of the pool, and a copy is a second");
        ProducerLease& operator=(ProducerLease const&) = delete("a lease names one channel for its life");
        [[nodiscard]] ProducerLease(ProducerLease&&) noexcept = default;
        ProducerLease&
        operator=(ProducerLease&&) = delete("an assignment over a live lease would end it with no deposit");
        ~ProducerLease() = default;

        // The claim of a drain of the channel of the lease (DrainClaim).  The
        // lease proves that no producer handle lives: the pool gave it with a
        // sum of zero, and it lends no share while the root is out.  The sum
        // of the upgrade read the end of each producer handle with acquire
        // order, so the drain finds each item that a producer published.  The
        // claim holds the claim of the producer side, so no deposit gives the
        // root back while the claim lives.
        [[nodiscard]] DrainClaim claim_drain() & noexcept { return channel_of_().claim_drain_(); }

        // Scoped exclusive access to the ring of the channel of the lease, as
        // the access door of a wire gives it.  The lease proves that no
        // producer handle lives, and the consumer token proves that no
        // consumer handle lives.  The consumer token comes back, so the caller
        // can open the consumer again.  The body has the gates of the access
        // door of the channel.
        template <typename Body>
            requires RecombinedAccessBody<Body, RecombinedRing> && ::foundation::core::FrameGates<Body>
        [[nodiscard]] ::foundation::permissions::Permission<consumer_tag, Brand>
        with_recombined_access(::foundation::permissions::Permission<consumer_tag, Brand>&& consumer,
                               Body&& body) & noexcept(::foundation::linear::LentNothrowCall<Body, RecombinedRing&>) {
            ::foundation::linear::lend_kept(body);
            channel_of_().recombined_access_(std::forward<Body>(body));
            return std::move(consumer);
        }

        // Scoped exclusive access to the ring of a pool channel.  The consumer
        // root of a pool stays in the consumer pool, so the access takes it out
        // at rest (the consumer side): a live consumer handle ends the process
        // there, and no consumer handle starts while the body runs.
        template <typename Body>
            requires(is_consumer_pooled)
                 && RecombinedAccessBody<Body, RecombinedRing> && ::foundation::core::FrameGates<Body>
        void
        with_recombined_access(Body&& body) & noexcept(::foundation::linear::LentNothrowCall<Body, RecombinedRing&>) {
            ::foundation::linear::lend_kept(body);
            channel_of_().recombined_access_(std::forward<Body>(body));
        }

        // Gives the root back to the pool of the channel, and the pool lends
        // again.  The call takes the claim of the producer side, so a deposit
        // while a recombined access or a drain claim of the channel runs ends
        // the process.  The pool keeps its own test of the Identity of the
        // lease (SharedPermissionPool::deposit_exclusive).
        void deposit() && noexcept {
            channel_of_().deposit_root_(std::move(root_));
            channel_.unbind();
        }
    };

    // Takes the producer root of a merge or a lanes channel out of its pool
    // when no producer handle lives, or gives no value while one lives.  The
    // root comes out as the lease of this channel (ProducerLease).  While the
    // root is out, the pool lends no share, so no push lands: a live consumer
    // can drain the ring to empty with no push at the same time.  The lease
    // opens the recombined access and the claim of a drain, and its deposit
    // gives the root back, and the pool lends again.  The result type is
    // deduced: an Option of the lease in a declaration would complete the
    // channel inside the lease, which holds a binding of it.
    //
    // A claim door: its result is the lease, a proof of the channel, which one
    // upgrade of the pool makes.  The write of the parked root after that
    // upgrade happens only on the thread that won it, until that thread
    // deposits the lease.  A producer handle ends at a time that the
    // schedule decides, so the door takes the tag of Nondet.
    [[nodiscard]] auto try_withdraw_producer_root(::foundation::effects::cap::Nondet nondet) noexcept
        requires(is_pooled)
    {
        using Withdrawn = ::foundation::core::Option<ProducerLease>;
        CRUCIBLE_LET_ELSE(root, producer_pool_.try_upgrade(nondet), Withdrawn{::foundation::core::none});
        return Withdrawn::some(ProducerLease{*this, std::move(root)});
    }

    // The producer root of a merge or a lanes channel at rest, as the lease
    // of this channel, for an owner of the channel that ends with no context,
    // such as a destructor that drains the ring
    // (SharedPermissionPool::claim_exclusive_at_rest).  The door has no
    // context because a destructor has none.  It ends the
    // process only on a live producer handle or a root out, which correct
    // code never has: the owner holds the fact that each producer handle
    // ended before its end, so the outcome is certain.  A caller with a tag of
    // Nondet takes the lease with try_withdraw_producer_root.  A claim door:
    // its result is the lease, a proof of the channel, which one upgrade of
    // the pool makes.
    [[nodiscard]] ProducerLease claim_producer_root_at_rest() noexcept
        requires(is_pooled)
    {
        return ProducerLease{*this, producer_pool_.claim_exclusive_at_rest()};
    }

    // The count of the pool shares of a merge or a lanes channel that producer
    // handles hold.
    [[nodiscard]] std::uint64_t outstanding_producers() const noexcept
        requires(is_pooled)
    {
        return producer_pool_.outstanding();
    }

    // Always false for a wire channel, which has no pool: the linear
    // permissions and the claims are what prove single ownership.
    [[nodiscard]] static constexpr bool is_exclusive_active() noexcept
        requires(Form == ChannelForm::wire)
    {
        return false;
    }

    // True while the producer root of a merge or a lanes channel is out of its
    // pool.
    [[nodiscard]] bool is_exclusive_active() const noexcept
        requires(is_pooled)
    {
        return producer_pool_.is_exclusive_out();
    }

    [[nodiscard]] bool empty_approx(::foundation::effects::cap::Nondet nondet) const noexcept {
        return side_.ring_.empty_approx(nondet);
    }
    [[nodiscard]] std::size_t size_approx(::foundation::effects::cap::Nondet nondet) const noexcept {
        return side_.ring_.size_approx(nondet);
    }
    [[nodiscard]] static constexpr std::size_t capacity() noexcept { return channel_capacity; }

    // True when the last producer handle ended and no handle opened the
    // channel after it, or when each lane of a lanes channel ended.  A
    // snapshot for a test: a consumer reads the end through try_receive.
    [[nodiscard]] bool is_closed() const noexcept { return parts::is_closed(side_.ring_, side_.producers_); }

private:
    // The claim of a drain of a pooled form, for the door of its lease.
    [[nodiscard]] DrainClaim claim_drain_() noexcept
        requires(is_pooled)
    {
        return DrainClaim{*this};
    }

    // The body of the recombined access of each form: the access door of a
    // wire and the access door of the lease of a pooled form.  A second root
    // of the same call site has the same brand, so the body also holds the
    // claim of each role: a live handle ends the process here, and no handle
    // can start while the body runs.  The body gets the ring of the access:
    // it can fill the ring before the first session.  The drain empties what
    // the last session left.
    template <typename Body>
    void recombined_access_(Body&& body) noexcept(::foundation::linear::LentNothrowCall<Body, RecombinedRing&>) {
        producer_claim_.take(parts::access_text);
        consumer_root_slot root =
            take_consumer_side_("recombined access to a channel while its consumer handle lives.");
        {
            RecombinedRing ring{*this};
            ::foundation::linear::call_lent(std::forward<Body>(body), ring);
        }
        release_consumer_side_(std::move(root));
        producer_claim_.release();
    }

    // The consumer side of a drain or a recombined access: the claim of the
    // consumer role, which a live consumer handle of each form but the pool
    // holds.  A consumer handle of a pool holds a share of the consumer pool
    // and no claim, so the side of a pool also takes the consumer root out of
    // that pool at rest, and the holder of the side keeps it.  A live consumer
    // handle of a pool then ends the process here, as a live consumer handle of
    // another form ends it at the claim, and the pool lends no share until the
    // release deposits the root.
    [[nodiscard]] consumer_root_slot take_consumer_side_(::foundation::core::TextView text) noexcept {
        consumer_claim_.take(text);
        if constexpr (is_consumer_pooled) {
            return consumer_pool_.claim_exclusive_at_rest();
        } else {
            return no_consumer_pool_{};
        }
    }

    // Gives the consumer side back: the root of a pool to its pool, and the
    // claim of the consumer role.
    void release_consumer_side_(consumer_root_slot&& root) noexcept {
        if constexpr (is_consumer_pooled) {
            consumer_pool_.deposit_exclusive(std::move(root));
        } else {
            static_cast<void>(root);
        }
        consumer_claim_.release();
    }

    // The two sides of a drain, in the order of each claim: the claim of the
    // producer side, then the consumer side.
    [[nodiscard]] consumer_root_slot take_drain_sides_() noexcept {
        producer_claim_.take(parts::drain_producer_text);
        return take_consumer_side_(parts::drain_consumer_text);
    }

    // The deposit of the lease of a pooled form.  It takes the claim of the
    // producer side, so a deposit while a recombined access or a drain runs
    // ends the process.  A deposit while the root is in the pool cannot
    // occur: only a lease of this channel deposits, and it consumes itself.
    void deposit_root_(::foundation::permissions::ExclusiveLease<producer_tag, Brand>&& root) noexcept
        requires(is_pooled)
    {
        producer_claim_.take(parts::deposit_text);
        producer_pool_.deposit_exclusive(std::move(root));
        producer_claim_.release();
    }

    // The body of DrainClaim::drain, which only a claim of this channel
    // calls.  The claim holds the role of the consumer, so the drain of the
    // parts takes the proof of the one consumer of the ring.  A lanes channel
    // gives a new set of lane tokens when the drain of its ring opened each
    // lane, and no set when it kept the open lanes.  That one branch stays
    // here, because only the channel mints a token.
    template <typename Drop>
    auto drain_(Drop&& drop) noexcept {
        if constexpr (Form == ChannelForm::lanes) {
            using tokens = ::foundation::core::Option<lane_tokens_t<PermissionedChannel>>;
            if (parts::drain(side_.ring_, prove_consumer_(), std::forward<Drop>(drop))
                == LaneDrainEnd::open_lanes_kept) {
                return tokens{::foundation::core::none};
            }
            return tokens::some(mint_lane_tokens_());
        } else {
            parts::drain(side_.ring_, prove_consumer_(), std::forward<Drop>(drop));
        }
    }

    // A set of lane tokens, one for each lane, in the order of the lanes
    // (lane tokens).  The callers mint a set only for a new stream: the first
    // set of mint_lanes_channel, and the set of a drain after each lane ended.
    [[nodiscard]] auto mint_lane_tokens_() noexcept
        requires(Form == ChannelForm::lanes)
    {
        return [this]<std::size_t... Lane>(std::index_sequence<Lane...>) noexcept {
            return lane_tokens_t<PermissionedChannel>{LaneToken{*this, ::foundation::core::index<Lane>()}...};
        }(std::make_index_sequence<static_cast<std::size_t>(lane_count)>{});
    }

    // The proof of a push and the proof of a pop of each form, which the
    // bodies of the parts take: the proofs of the two sides of the ring of a
    // wire (the proven form of fixy/concurrent/SpscRing.h), the proof of the
    // consumer of the ring of a merge or of the lanes (the writers of
    // fixy/concurrent/MergeRing.h and of fixy/concurrent/LaneRing.h), and an
    // empty proof of a push of a pooled form.  The ring names this channel as
    // its owner, so only this channel makes them, each for one call.  Only the
    // handle of each role, a drain and a recombined access call them.  The
    // handle holds the linear token and the claim of its role, and a drain
    // and a recombined access hold the claim of each role, so the one writer
    // of each side is a fact of the types.  The return types are deduced,
    // because the parts of each form name their own proof types.
    [[nodiscard]] static constexpr auto prove_producer_() noexcept { return typename parts::producer_proof{}; }

    [[nodiscard]] static constexpr auto prove_consumer_() noexcept { return typename parts::consumer_proof{}; }

    // The proof of a lane of the lanes form (the writers of
    // fixy/concurrent/LaneRing.h).  The ring names this channel as its owner,
    // so only this channel mints it.  Two callers mint one: the token of a
    // lane, which holds the proof for one stream and gives it to the handle of
    // the lane for its life, and the push of a recombined access, which ends
    // the proof after the push while the lease keeps each producer out.
    [[nodiscard]] static constexpr auto prove_lane_(lane_index lane) noexcept
        requires(Form == ChannelForm::lanes)
    {
        return typename ring_type::LaneProof{lane};
    }

    // The end of a producer handle of a wire with its token.  It is the last
    // producer, so it closes the channel, and it gives its producer role back.
    // A handle ends one time, so the end is cold (ProducerSide::end_producer).
    CRUCIBLE_COLD void end_producer_(typename parts::lane&& lane) noexcept
        requires(Form == ChannelForm::wire)
    {
        parts::end_producer(side_.ring_, side_.producers_, static_cast<typename parts::lane&&>(lane));
        producer_claim_.release();
    }

    // The release door of a wire producer: the channel stays open.  It is cold
    // for the reason of end_producer_.
    CRUCIBLE_COLD void release_producer_() noexcept
        requires(Form == ChannelForm::wire)
    {
        side_.producers_.release_producer();
        producer_claim_.release();
    }

    // The ring and the roster of the producers (ProducerSide).
    ProducerSide side_{*this};
    // The claim of the producer side.  A wire producer handle holds it for its
    // life.  On a pooled form, the recombined access, the drain and the deposit
    // of the producer root hold it, so two of them never overlap.
    ::foundation::EndpointClaim producer_claim_;
    [[no_unique_address]] typename parts::producer_pool producer_pool_;
    ::foundation::EndpointClaim consumer_claim_;
    // The pool of the consumer side of a pool channel (the consumer side).
    // Each other form has none.
    [[no_unique_address]] consumer_pool_type consumer_pool_;
};

// The producer handle of a frame (the frame doors): the producer end of a
// channel on the scope brand of one call of a frame door.  The handle derives
// from its end privately, so no code outside it binds a reference to the end,
// and it shows each door of the end.  The constructor is private, and the key
// of the frame doors is its one friend, so only a frame door builds a handle.
// The end of a wire is linear, so the handle of a wire is linear too.  The
// handle serves the ends of this header and of fixy/concurrent/
// PermissionedBoxChannel.h.  Its first argument is the channel, which is no
// linear value, so the handle marks its own end, and the drop door ends it
// (foundation/Linear.h).
template <class Channel, ::foundation::brand::IsBrand Scope>
class [[nodiscard]][[= ::foundation::linear::linear_when<Channel::ProducerEnd::channel_form == ChannelForm::wire>]]
    ProducerHandle : private Channel::ProducerEnd {
    using End = typename Channel::ProducerEnd;

    [[nodiscard]] explicit ProducerHandle(End&& end) noexcept : End{std::move(end)} {}
    friend class ChannelFrameKey;

public:
    using row_discipline = typename End::row_discipline;
    using row_payload = typename End::row_payload;
    using brand_type = typename End::brand_type;
    using channel_type = typename End::channel_type;
    // The scope brand of the frame of the handle.
    using scope_type = Scope;
    static constexpr std::size_t per_call_working_set = End::per_call_working_set;
    static constexpr ChannelForm channel_form = End::channel_form;
    static constexpr std::size_t channel_capacity = End::channel_capacity;

    [[nodiscard]] ProducerHandle(ProducerHandle&&) noexcept = default;
    ProducerHandle(ProducerHandle const&) =
        delete("a producer handle owns the producer token or one pool share, and a copy would duplicate it");
    ProducerHandle& operator=(ProducerHandle const&) =
        delete("a producer handle owns the producer token or one pool share, and an assignment would overwrite it");
    ProducerHandle& operator=(ProducerHandle&&) =
        delete("a producer handle binds to one channel for its life, and an assignment would orphan its token");
    ~ProducerHandle() = default;

    // The end whose doors the handle shows.  The shape traits of fixy/
    // concurrent/HandleTraits.h read the signature of each door there.
    using frame_end_type = End;

    // The doors of the end.  Each door forwards to the door of the same name
    // of the end, which gives a value and no reference or address into the
    // channel.  The handle states each door as its own member, with the
    // parameters of the door of the end and a deduced result, so the rule
    // escape-doors reads it and a call converts its arguments as before.  A
    // door that a form of the end lacks takes a constraint, so no other form
    // instantiates it.
    [[nodiscard]] static constexpr std::size_t capacity() noexcept { return End::capacity(); }

    [[nodiscard]] constexpr auto channel_identity() const noexcept { return End::channel_identity(); }

    void close() && noexcept
        requires requires(End&& end) { static_cast<End&&>(end).close(); }
    {
        static_cast<End&&>(*this).close();
    }

    [[nodiscard]] auto empty_approx(::foundation::effects::cap::Nondet nondet) const noexcept {
        return End::empty_approx(nondet);
    }

    [[nodiscard]] auto release() && noexcept
        requires requires(End&& end) { static_cast<End&&>(end).release(); }
    {
        return static_cast<End&&>(*this).release();
    }

    [[nodiscard]] auto size_approx(::foundation::effects::cap::Nondet nondet) const noexcept {
        return End::size_approx(nondet);
    }

    // The push of a value channel takes the value by reference to const, and
    // the push of a channel of owners takes the owner by move.  A forward of a
    // push, a pop or a receive is always inline, so the handle adds no call to
    // the one of its end.
    [[nodiscard]] CRUCIBLE_HOT auto try_push(row_payload const& item) noexcept
        requires requires(End& end, row_payload const& value) { end.try_push(value); }
    {
        return End::try_push(item);
    }

    [[nodiscard]] CRUCIBLE_HOT auto try_push(row_payload&& item) noexcept
        requires(!requires(End& end, row_payload const& value) { end.try_push(value); })
             && requires(End& end, row_payload&& value) { end.try_push(static_cast<row_payload&&>(value)); }
    {
        return End::try_push(static_cast<row_payload&&>(item));
    }

    // The batch push of an end that gives it (the batches).  It drops the
    // pushed items from rest.
    [[nodiscard]] CRUCIBLE_HOT auto try_push_batch(::foundation::core::View<row_payload const>& rest) noexcept
        requires requires(End& end, ::foundation::core::View<row_payload const>& items) { end.try_push_batch(items); }
    {
        return End::try_push_batch(rest);
    }

    // The lane of the producer of a lanes channel, or the lane that the
    // producer of a merge claimed.
    [[nodiscard]] constexpr auto lane() const noexcept
        requires(channel_form == ChannelForm::lanes || channel_form == ChannelForm::merge)
    {
        return End::lane();
    }

    // The push that waits of an end that gives it as a member, such as the
    // end of a channel of Box objects.
    template <WaitPolicy Policy = DefaultSpin, class Ctx>
        requires requires(End& end, Ctx const& ctx, EventCount& room, row_payload&& item) {
            end.template push_waiting<Policy>(ctx, room, std::move(item));
        }
    void push_waiting(Ctx const& ctx, EventCount& room, row_payload&& item) noexcept {
        End::template push_waiting<Policy>(ctx, room, std::move(item));
    }
};

// The consumer handle of a frame (the frame doors): the consumer end of a
// channel on the scope brand of one call of a frame door, as ProducerHandle
// is for the producer.  The consumer end of each form but the pool is linear,
// and the handle of a pool holds a share of its consumer pool.
template <class Channel, ::foundation::brand::IsBrand Scope>
class [[nodiscard]][[= ::foundation::linear::linear_when<Channel::ConsumerEnd::channel_form != ChannelForm::pool>]]
    ConsumerHandle : private Channel::ConsumerEnd {
    using End = typename Channel::ConsumerEnd;

    [[nodiscard]] explicit ConsumerHandle(End&& end) noexcept : End{std::move(end)} {}
    friend class ChannelFrameKey;

public:
    using row_discipline = typename End::row_discipline;
    using row_payload = typename End::row_payload;
    using brand_type = typename End::brand_type;
    using channel_type = typename End::channel_type;
    // The scope brand of the frame of the handle.
    using scope_type = Scope;
    static constexpr std::size_t per_call_working_set = End::per_call_working_set;
    static constexpr ChannelForm channel_form = End::channel_form;
    static constexpr std::size_t channel_capacity = End::channel_capacity;

    [[nodiscard]] ConsumerHandle(ConsumerHandle&&) noexcept = default;
    ConsumerHandle(ConsumerHandle const&) =
        delete("a consumer handle owns the consumer token, and a copy would duplicate the linear token");
    ConsumerHandle& operator=(ConsumerHandle const&) =
        delete("a consumer handle owns the consumer token, and an assignment would overwrite the linear token");
    ConsumerHandle& operator=(ConsumerHandle&&) =
        delete("a consumer handle binds to one channel for its life, and the pop of each ring has one consumer");
    ~ConsumerHandle() = default;

    // The end whose doors the handle shows, as for the producer handle.
    using frame_end_type = End;

    // The doors of the end, as the producer handle states them.
    [[nodiscard]] static constexpr std::size_t capacity() noexcept { return End::capacity(); }

    [[nodiscard]] constexpr auto channel_identity() const noexcept { return End::channel_identity(); }

    [[nodiscard]] auto empty_approx(::foundation::effects::cap::Nondet nondet) const noexcept {
        return End::empty_approx(nondet);
    }

    [[nodiscard]] bool is_closed() const noexcept { return End::is_closed(); }

    // The wait states the gate of the wait of the end, so a refusal names it.
    template <WaitPolicy Policy = DefaultSpin, class Ctx, class... PopTag>
        requires CtxFitsWaitPolicy<Ctx, Policy>
              && requires(End& end, Ctx const& ctx, EventCount& events, PopTag... tag) {
                     end.template receive_waiting<Policy>(ctx, events, tag...);
                 }
    [[nodiscard]] auto receive_waiting(Ctx const& ctx, EventCount& events, PopTag... tag) noexcept {
        return End::template receive_waiting<Policy>(ctx, events, tag...);
    }

    [[nodiscard]] auto release() && noexcept
        requires requires(End&& end) { static_cast<End&&>(end).release(); }
    {
        return static_cast<End&&>(*this).release();
    }

    [[nodiscard]] auto size_approx(::foundation::effects::cap::Nondet nondet) const noexcept {
        return End::size_approx(nondet);
    }

    // The pop of a wire and of a lanes channel takes no tag, and the pop of a
    // merge and of a pool takes the tag of Nondet (the pops of
    // detail::consumer_pops).
    [[nodiscard]] CRUCIBLE_HOT auto try_pop() noexcept
        requires requires(End& end) { end.try_pop(); }
    {
        return End::try_pop();
    }

    [[nodiscard]] CRUCIBLE_HOT auto try_pop(::foundation::effects::cap::Nondet nondet) noexcept
        requires requires(End& end, ::foundation::effects::cap::Nondet tag) { end.try_pop(tag); }
    {
        return End::try_pop(nondet);
    }

    [[nodiscard]] CRUCIBLE_HOT auto try_receive() noexcept
        requires requires(End& end) { end.try_receive(); }
    {
        return End::try_receive();
    }

    [[nodiscard]] CRUCIBLE_HOT auto try_receive(::foundation::effects::cap::Nondet nondet) noexcept
        requires requires(End& end, ::foundation::effects::cap::Nondet tag) { end.try_receive(tag); }
    {
        return End::try_receive(nondet);
    }

    // The batch receive of an end that gives it (the batches): with no tag for
    // a wire, and with the tag of Nondet for a merge.  The handle states the
    // gate of the body too, so a refusal names it.
    template <class Body>
        requires detail::BatchBody<Body, row_payload>
              && requires(End& end, Body&& lent) { end.try_receive_batch(static_cast<Body&&>(lent)); }
    [[nodiscard]] CRUCIBLE_HOT auto try_receive_batch(Body&& body) noexcept {
        return End::try_receive_batch(static_cast<Body&&>(body));
    }

    template <class Body>
        requires detail::BatchBody<Body, row_payload>
              && requires(End& end, ::foundation::effects::cap::Nondet tag, Body&& lent) {
                     end.try_receive_batch(tag, static_cast<Body&&>(lent));
                 }
    [[nodiscard]] CRUCIBLE_HOT auto try_receive_batch(::foundation::effects::cap::Nondet nondet, Body&& body) noexcept {
        return End::try_receive_batch(nondet, static_cast<Body&&>(body));
    }
};

template <class... Refused, class Channel, class Body, ::foundation::brand::IsBrand Scope>
    requires(sizeof...(Refused) == 0) && ChannelOfForm<Channel, ChannelForm::wire>
         && HandleFrameLeaves<Body, Scope, detail::producer_handle_of_t<Channel, Scope>>
         && ::foundation::core::ReachesNoOwnerOf<Body, Channel>
auto with_producer(
    Channel& channel,
    ::foundation::permissions::Permission<typename Channel::producer_tag, typename Channel::brand_type>&& token,
    Body&& body) noexcept
    -> ::foundation::core::scope_result_t<Scope, detail::producer_body_result_t<Body, Channel, Scope>> {
    ChannelFrameKey const key{};
    return ::foundation::linear::call_once(static_cast<Body&&>(body),
                                           ChannelFrameKey::build_handle_<detail::producer_handle_of_t<Channel, Scope>>(
                                               channel.producer(key, std::move(token))));
}

template <class... Refused, class Channel, class Body, ::foundation::brand::IsBrand Scope>
    requires(sizeof...(Refused) == 0) && PooledProducerChannel<Channel>
         && HandleFrameLeaves<Body, Scope, detail::producer_handle_of_t<Channel, Scope>> && LendDoorBody<Body>
         && ::foundation::core::ReachesNoOwnerOf<Body, Channel>
auto with_producer(Channel& channel, ::foundation::effects::cap::Nondet nondet, Body&& body) noexcept
    -> ::foundation::core::scope_result_t<
        Scope, detail::lend_result_t<Body, detail::producer_body_result_t<Body, Channel, Scope>>> {
    using handle_type = detail::producer_handle_of_t<Channel, Scope>;
    using result_type = ::foundation::linear::once_result_t<Body, handle_type>;
    ChannelFrameKey const key{};
    CRUCIBLE_LET_ELSE(lent, channel.producer(key, nondet),
                      detail::refuse_lend_<Body, result_type>(static_cast<Body&&>(body)));
    handle_type handle = ChannelFrameKey::build_handle_<handle_type>(std::move(lent));
    if constexpr (std::is_void_v<result_type>) {
        ::foundation::linear::call_once(static_cast<Body&&>(body), std::move(handle));
        return detail::lent_value_<Body, result_type>(::foundation::core::Unit{});
    } else {
        return detail::lent_value_<Body, result_type>(
            ::foundation::linear::call_once(static_cast<Body&&>(body), std::move(handle)));
    }
}

template <class... Refused, class Token, class Body, ::foundation::brand::IsBrand Scope>
    requires(sizeof...(Refused) == 0) && LaneLendCanRefuse<Token>
         && HandleFrameLeaves<Body, Scope, detail::producer_handle_of_t<typename Token::channel_type, Scope>>
         && LendDoorBody<Body> && ::foundation::core::ReachesNoOwnerOf<Body, typename Token::channel_type>
auto with_producer(::foundation::effects::cap::Nondet nondet, Token&& token, Body&& body) noexcept
    -> ::foundation::core::scope_result_t<
        Scope, detail::lane_lend_result_t<Token, Body, detail::lane_body_result_t<Body, Token, Scope>>> {
    using Channel = typename Token::channel_type;
    using handle_type = detail::producer_handle_of_t<Channel, Scope>;
    using result_type = ::foundation::linear::once_result_t<Body, handle_type>;
    using lend_result = detail::lane_lend_result_t<Token, Body, result_type>;
    ChannelFrameKey const key{};
    CRUCIBLE_LET_ELSE(
        lent, Channel::lend_producer(key, nondet, token),
        detail::refuse_lane_lend_<Token, Body, result_type>(static_cast<Token&&>(token), static_cast<Body&&>(body)));
    handle_type handle = ChannelFrameKey::build_handle_<handle_type>(
        Channel::producer(key, std::move(lent), static_cast<Token&&>(token)));
    if constexpr (std::is_void_v<result_type>) {
        ::foundation::linear::call_once(static_cast<Body&&>(body), std::move(handle));
        return lend_result{::foundation::core::Unit{}};
    } else {
        return lend_result{::foundation::linear::call_once(static_cast<Body&&>(body), std::move(handle))};
    }
}

template <class... Refused, class Token, class Body, ::foundation::brand::IsBrand Scope>
    requires(sizeof...(Refused) == 0) && LaneTokenByMove<Token> && (!LaneLendCanRefuse<Token>)
         && HandleFrameLeaves<Body, Scope, detail::producer_handle_of_t<typename Token::channel_type, Scope>>
         && ::foundation::core::ReachesNoOwnerOf<Body, typename Token::channel_type>
auto with_producer(::foundation::effects::cap::Nondet nondet, Token&& token, Body&& body) noexcept
    -> ::foundation::core::scope_result_t<Scope, detail::lane_body_result_t<Body, Token, Scope>> {
    using Channel = typename Token::channel_type;
    ChannelFrameKey const key{};
    auto lent = Channel::lend_producer(key, nondet, token);
    return ::foundation::linear::call_once(static_cast<Body&&>(body),
                                           ChannelFrameKey::build_handle_<detail::producer_handle_of_t<Channel, Scope>>(
                                               Channel::producer(key, std::move(lent), static_cast<Token&&>(token))));
}

template <class... Refused, class Channel, class Body, ::foundation::brand::IsBrand Scope>
    requires(sizeof...(Refused) == 0) && (!PooledConsumerChannel<Channel>)
         && HandleFrameLeaves<Body, Scope, detail::consumer_handle_of_t<Channel, Scope>>
         && ::foundation::core::ReachesNoOwnerOf<Body, Channel>
auto with_consumer(
    Channel& channel,
    ::foundation::permissions::Permission<typename Channel::consumer_tag, typename Channel::brand_type>&& token,
    Body&& body) noexcept
    -> ::foundation::core::scope_result_t<Scope, detail::consumer_body_result_t<Body, Channel, Scope>> {
    ChannelFrameKey const key{};
    return ::foundation::linear::call_once(static_cast<Body&&>(body),
                                           ChannelFrameKey::build_handle_<detail::consumer_handle_of_t<Channel, Scope>>(
                                               channel.consumer(key, std::move(token))));
}

template <class... Refused, class Channel, class Body, ::foundation::brand::IsBrand Scope>
    requires(sizeof...(Refused) == 0) && PooledConsumerChannel<Channel>
         && HandleFrameLeaves<Body, Scope, detail::consumer_handle_of_t<Channel, Scope>> && LendDoorBody<Body>
         && ::foundation::core::ReachesNoOwnerOf<Body, Channel>
auto with_consumer(Channel& channel, ::foundation::effects::cap::Nondet nondet, Body&& body) noexcept
    -> ::foundation::core::scope_result_t<
        Scope, detail::lend_result_t<Body, detail::consumer_body_result_t<Body, Channel, Scope>>> {
    using handle_type = detail::consumer_handle_of_t<Channel, Scope>;
    using result_type = ::foundation::linear::once_result_t<Body, handle_type>;
    ChannelFrameKey const key{};
    CRUCIBLE_LET_ELSE(lent, channel.consumer(key, nondet),
                      detail::refuse_lend_<Body, result_type>(static_cast<Body&&>(body)));
    handle_type handle = ChannelFrameKey::build_handle_<handle_type>(std::move(lent));
    if constexpr (std::is_void_v<result_type>) {
        ::foundation::linear::call_once(static_cast<Body&&>(body), std::move(handle));
        return detail::lent_value_<Body, result_type>(::foundation::core::Unit{});
    } else {
        return detail::lent_value_<Body, result_type>(
            ::foundation::linear::call_once(static_cast<Body&&>(body), std::move(handle)));
    }
}

template <class... Refused, class Channel, class Body, ::foundation::brand::IsBrand Scope>
    requires(sizeof...(Refused) == 0) && ChannelOfForm<Channel, ChannelForm::wire>
         && HandleFrameLeaves<Body, Scope, detail::producer_handle_of_t<Channel, Scope>,
                              detail::consumer_handle_of_t<Channel, Scope>>
         && ::foundation::core::ReachesNoOwnerOf<Body, Channel>
auto with_ends(Channel& channel,
               ::foundation::permissions::Permission<typename Channel::producer_tag, typename Channel::brand_type>&&
                   producer_token,
               ::foundation::permissions::Permission<typename Channel::consumer_tag, typename Channel::brand_type>&&
                   consumer_token,
               Body&& body) noexcept
    -> ::foundation::core::scope_result_t<Scope, detail::ends_body_result_t<Body, Channel, Scope>> {
    ChannelFrameKey const key{};
    // The producer end opens first, so the claims of the two roles come in
    // one order on each call.
    auto producer = ChannelFrameKey::build_handle_<detail::producer_handle_of_t<Channel, Scope>>(
        channel.producer(key, std::move(producer_token)));
    auto consumer = ChannelFrameKey::build_handle_<detail::consumer_handle_of_t<Channel, Scope>>(
        channel.consumer(key, std::move(consumer_token)));
    return ::foundation::linear::call_once(static_cast<Body&&>(body), std::move(producer), std::move(consumer));
}

// A producer of a channel of values: the producer end of the channel, or a
// handle of that end.  The producer of a channel of Box objects names the
// channel of its words, and its end is no end of that channel, so it is no
// producer of values.
template <class Producer>
concept ValueProducer =
    std::same_as<Producer, typename Producer::channel_type::ProducerEnd>
    || std::same_as<Producer, ProducerHandle<typename Producer::channel_type, typename Producer::scope_type>>;

// Pushes item through the producer.  While the channel is full, the
// call waits by Policy (the policy of fixy/concurrent/EventCount.h): it spins
// for the time of the policy and then parks on room.  The
// condition of the wait is a push, so the push after the entry of a park in
// the count takes each cell that a pop freed before the entry.  A consumer
// that notifies room after each receive then loses no wake of this producer.
// The gate of the policy refuses a context of the hot path, because that
// context owns no Block.  The call is a free function, and
// it reaches the channel only through the push of the end, so an end has
// no door that the check of foundation/Transfer.h cannot read.
template <WaitPolicy Policy = DefaultSpin, class Ctx, class Producer>
    requires CtxFitsWaitPolicy<Ctx, Policy> && ValueProducer<Producer>
void push_waiting(Ctx const& ctx, Producer& producer, EventCount& room,
                  typename Producer::row_payload const& item) noexcept {
    // The wait lends the handle to the condition, so the handle stays the
    // linear value of its caller.
    wait_for<Policy>(ctx, room, producer, [&item](Producer& handle) noexcept { return handle.try_push(item); });
}

// Whether the parts of a lanes channel gave the first set of its lane tokens.
enum class FirstLanes : std::uint8_t {
    held = 0,
    taken = 1,
};

// The result of mint_lanes_channel: the channel, and the right to the first
// set of its lane tokens (lane tokens).  The channel cannot move, so neither
// can this holder, and it comes back as a prvalue.  Each part leaves only
// through a member door, which names the parts as its object: channel() lends
// the channel, and take_lanes() mints the first set from the channel one time,
// and gives no value after that.  So the result of each door holds a loan of
// the parts, and the rule view-escape refuses a token or a borrow of the
// channel that leaves the frame of the parts.  The parts hold no token: a
// holder of a token would read to that rule as a borrow of a channel outside
// it.  The end of the parts ends the channel.  A set that no caller took ends
// with no token, and its lanes stay open, as a lane that no producer opens.
template <class Channel>
    requires LanesChannelOfParts<Channel>
class [[nodiscard]] LanesChannelParts final {
public:
    // The parts of a lanes channel, for the mint, which alone holds the key.
    LanesChannelParts(LanesBuildKey<Channel> const& key,
                      ::foundation::permissions::Permission<typename Channel::producer_tag,
                                                            typename Channel::brand_type>&& producer_root) noexcept
        : channel_{key, std::move(producer_root)} {}

    LanesChannelParts(LanesChannelParts const&) = delete("the parts hold one channel and its one first set");
    LanesChannelParts& operator=(LanesChannelParts const&) = delete("the parts hold one channel for its life");
    ~LanesChannelParts() = default;

    // The channel of the parts, for the doors of the channel.
    [[nodiscard]] Channel& channel() & noexcept { return channel_; }

    // The first set of the lane tokens, one time: a second take gives no
    // value.  The state is own state of the parts, and no test of a second
    // object.
    [[nodiscard]] ::foundation::core::Option<lane_tokens_t<Channel>> take_lanes() & noexcept {
        using first_set = ::foundation::core::Option<lane_tokens_t<Channel>>;
        if (first_lanes_ == FirstLanes::taken) return first_set{::foundation::core::none};
        first_lanes_ = FirstLanes::taken;
        return first_set::some(channel_.first_lane_tokens_(LanesBuildKey<Channel>{}));
    }

private:
    Channel channel_;
    FirstLanes first_lanes_ = FirstLanes::held;
};

template <class Channel>
    requires LanesChannelOfParts<Channel>
auto mint_lanes_channel(::foundation::permissions::Permission<typename Channel::producer_tag,
                                                              typename Channel::brand_type>&& producer_root) noexcept
    -> LanesChannelParts<Channel> {
    LanesBuildKey<Channel> const key{};
    return LanesChannelParts<Channel>{key, std::move(producer_root)};
}

namespace detail {

template <typename Root>
struct channel_root_parts;

template <ChannelForm Form, typename UserTag, typename Brand>
struct channel_root_parts<::foundation::permissions::Permission<channel_tag::Whole<Form, UserTag>, Brand>> {
    static constexpr ChannelForm form = Form;
    using user_tag = UserTag;
    using brand = Brand;
};

}  // namespace detail

// The channel of a whole root of type Root.  The alias reads the form, the
// user tag and the brand off the root.  A root of the lanes form or of the
// merge form names the count of the lanes after it.
template <ChannelValue T, std::size_t Capacity, typename Root, LaneCount... Lanes>
using channel_t = PermissionedChannel<detail::channel_root_parts<Root>::form, T, Capacity,
                                      typename detail::channel_root_parts<Root>::user_tag,
                                      typename detail::channel_root_parts<Root>::brand, Lanes...>;

// The tag and the brand the witness roster names for this channel.  The check
// file of this header names them too, and no code builds a channel of them.
namespace detail::channel_witness {
struct WitnessTag {};
struct WitnessBrand {};
}  // namespace detail::channel_witness

// The tag and the brand that the witness row of the drain claim names.  No
// code builds a channel of them.  They are outside a detail namespace, so the
// witness fixture of the row uses no detail name.
namespace drain_claim_witness {
struct WitnessTag {};
struct WitnessBrand {};
}  // namespace drain_claim_witness

}  // namespace fixy::concurrent
