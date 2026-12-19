#pragma once

// A channel that owns the event counts of its waits (the parked form).
// A wait that parks on an event count ends only when the other side notifies
// the same count after it changes the condition of the wait.  With the counts
// outside the channel, a consumer that pops with try_pop, or that notifies
// another count, compiles, and a producer that parks on a full ring then
// never wakes.  The parked form holds the counts beside the channel, and each
// door of its ends notifies the count that its change can end a wait of:
//
//   - A push notifies items, and the close of the producer notifies items
//     after the end of the stream.  The consumer parks on items.
//   - A pop and a receive notify room.  The close of the consumer stores
//     that the consumer is gone and notifies each waiter of room.  The
//     producer parks on room.
//
// A wire holds one count of room.  A lanes channel and a merge hold one count
// of room for each lane (the lanes form and the merge form), so a pop of one
// lane wakes no producer of another lane.
//
// No door of a parked end takes an event count, so no caller can pair a wait
// with the wrong count.  Each door that notifies takes the context of the
// caller, because a notify that finds a waiter makes a system call, and the
// context of the hot path owns no Block.  The plain channel of the record
// path keeps its doors with no count, because each notify costs one seq_cst
// fence and one load of the count.
//
// Shape
//     ParkedChannel<Channel> holds a wire of fixy/concurrent/
//     PermissionedChannel.h or of fixy/concurrent/PermissionedBoxChannel.h
//     privately, so no door of the plain channel reaches its ring.  A push
//     door of a wire of Box objects takes the Box by move, and its refusal,
//     PushRefused, gives the Box back.  The parked form has the shape of
//     PermissionedChannel.h: its claim doors
//     take the key of the frame doors, and its handle aliases name the parked
//     handles below.  So the frame doors of that header open its ends, and
//     the scope brand and the gate of the result of each door hold for a
//     parked handle as for a plain one.  A claim door gives its end inside a
//     HandleKey, the one argument of the constructor of a parked handle, and
//     only the parked channel builds a key.  So only a frame door, through a
//     claim door, builds a parked handle.
//
// Ends
//     The producer end is linear.  close(ctx) && ends the stream and then
//     notifies items, so a consumer that parks after its last receive reads
//     the end.  release() && gives the token back and keeps the stream open,
//     so the condition of a parked consumer does not change, and the next
//     producer of the token pushes or closes.  must-consume reads that each
//     path ends in one of the two doors.  The destructor reports a producer
//     end that no door consumed in the builds with the oracles of the tests,
//     as the destructor of a live Linear of fixy/Qtt.h does.
//
//     The consumer end is linear too.  close(ctx) && stores that the consumer
//     is gone with release order, ends the consumer, and then notifies each
//     waiter of room.  A push that finds the ring full reads that state with
//     acquire order after the failed push, so a producer that parks on a full
//     ring ends with ConsumerGone when the consumer closes.  release() &&
//     gives the token back and keeps the stream, so a later consumer of the
//     token can open.  It is no end of the consumer: it notifies no one, and a
//     parked producer waits for the next consumer.  The open of a consumer
//     stores that a consumer is there before its handle exists.  A channel
//     starts with no consumer yet, and that is not a consumer that ended: a
//     push that finds the ring full before the first consumer opens parks, and
//     the first pop of that consumer wakes it.  So a producer that parks while
//     no consumer is open waits for one, with no bound.  push_waiting_until
//     gives the bound of a deadline.
//
//     Each end and each handle owes a consume at its end (owes_consume of
//     foundation/Linear.h), as a live fixy::Linear does.  So the generic
//     drop door and end_unrun_body refuse them at compile time: an end there
//     would notify nothing, and a waiter of the other side would park with
//     no wake.
//
// Stages
//     A stage takes a parked handle as an input or an output.  Each door of
//     the handle takes the context of its caller, so the body of the stage
//     names the context of its stage (fixy/concurrent/StageShape.h), and it
//     has no second context.  The two ends of one channel name the channel
//     and its identity, and state its capacity, so a pipeline joins them as it
//     joins the ends of a plain channel.  The body ends each of its parked
//     handles with close or release.
//
// Lanes form
//     A producer handle of a lanes channel holds one lane, and it parks on the
//     count of room of that lane.  At most one producer waits on each count.
//     mint_lanes_channel of fixy/concurrent/PermissionedChannel.h builds a
//     parked lanes channel and the first set of its lane tokens.  A parked
//     token holds the parked channel and the token of the same lane of the
//     inner channel, so the producer door reads the parked channel from it,
//     as the door of a plain lanes channel reads its channel.  A parked token
//     owes a consume: the producer door, or close(ctx) &&, which ends its
//     lane and notifies items.  The parked channel takes its root out of its
//     pool on no path, so its producer door lends with no refusal.
//     The consumer reads the lanes in the order of the turn, and it parks on
//     the one count of items while the lane of the turn is empty and open.  So
//     each push notifies items, and so does the end of a lane: close(ctx) &&
//     ends the lane.  A lane that no producer uses must be ended, as in the
//     plain form.
//
//     The consumer frees the cells of a lane only when it publishes the tail of
//     that lane (the room of fixy/concurrent/LaneRing.h): at each tail_interval
//     pops of the lane, and at the first Empty answer after an item, for each
//     lane of the turn.  Each publish notifies the count of its lane.  So a
//     producer that waits for room while the consumer waits for an item of
//     another lane gets each free cell before the consumer parks.  The door
//     that waits with no pop (wait_for_item_until) publishes before it waits,
//     too.
//
// Cost
//     Each push and each pop pays one seq_cst fence and one load of the count
//     that it notifies, and a notify that finds a waiter makes one system
//     call.  A pop of a lanes channel pays them only when it publishes a tail.

#include <fixy/Qtt.h>
#include <fixy/concurrent/ChannelEnd.h>
#include <fixy/concurrent/EventCount.h>
#include <fixy/concurrent/PermissionedChannel.h>
#include <fixy/concurrent/WorkingSet.h>
#include <fixy/os/Futex.h>

#include <foundation/Brand.h>
#include <foundation/ByteSeal.h>
#include <foundation/ChannelBinding.h>
#include <foundation/Linear.h>
#include <foundation/Pinned.h>
#include <foundation/Platform.h>
#include <foundation/Transfer.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Fatal.h>
#include <foundation/core/Index.h>
#include <foundation/core/Oracle.h>
#include <foundation/core/Ref.h>
#include <foundation/effects/Effect.h>
#include <foundation/permissions/Permission.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <utility>

namespace fixy::concurrent {

// Why a push of a parked producer did not take its item.
enum class PushRefusal : std::uint8_t {
    // The ring is full, and a consumer can still pop.
    Full = 0,
    // The consumer ended, so no pop frees a cell.
    ConsumerGone = 1,
};

// The refusal of a push that moves its item, such as the push of a Box
// through a parked wire of Box objects: the item that the ring did not take,
// and why.  The class is linear, so must-consume reads that the caller takes
// the item back, or ends the refusal at a named door, on each path.  So no
// refusal loses its item in silence, and a Result of a refusal is a linear
// sum, which a caller cannot discard.  The checked lifetime start of
// foundation/Lifetime.h refuses the class, so no start over bytes forges a
// refusal.
template <class Item>
class [[nodiscard]][[= ::foundation::linear::linear{}]][[= ::foundation::lifetime::no_start_over_bytes{}]]
    PushRefused final {
public:
    [[nodiscard]] PushRefused(Item&& item, PushRefusal why) noexcept : item_{std::move(item)}, why_{why} {}

    [[nodiscard]] PushRefused(PushRefused&&) noexcept = default;
    PushRefused(PushRefused const&) = delete("a refusal holds the one item of a push");
    PushRefused& operator=(PushRefused const&) = delete("a refusal holds the one item of a push");
    PushRefused& operator=(PushRefused&&) = delete("a refusal holds the one item of a push");
    ~PushRefused() = default;

    // Why the ring did not take the item.
    [[nodiscard]] PushRefusal reason() const noexcept { return why_; }

    // The item back, for a later push or for its own end.
    [[nodiscard]] Item take_item() && noexcept { return std::move(item_); }

private:
    Item item_;
    PushRefusal why_ = PushRefusal::Full;
};

template <class Channel, ::foundation::brand::IsBrand Scope>
class ParkedProducerHandle;
template <class Channel, ::foundation::brand::IsBrand Scope>
class ParkedConsumerHandle;

namespace detail {

// The counts of room of a parked channel: one for each lane of a lanes channel
// and of a merge, and one for a wire.
template <class Channel>
inline constexpr std::size_t parked_room_count_v = 1;
template <class Channel>
    requires ChannelOfForm<Channel, ChannelForm::lanes> || ChannelOfForm<Channel, ChannelForm::merge>
inline constexpr std::size_t parked_room_count_v<Channel> = static_cast<std::size_t>(Channel::lane_count);

}  // namespace detail

// The parked form of a wire (the shape).  Channel is a wire of fixy/
// concurrent/PermissionedChannel.h, whose push takes a value by reference to
// const, or a wire of fixy/concurrent/PermissionedBoxChannel.h, whose push
// takes a Box by move.  A push door of a wire of values refuses with a
// PushRefusal, and the caller keeps its value.  A push door of a wire that
// moves its items refuses with a PushRefused, which gives the item back.
//
// Channel can also be a merge of the two headers (the merge form).  The pool
// of the merge holds the producer root, and each producer handle holds one
// share, which a frame door lends, and the lane that it claimed.  The producer
// end of a merge has close and no release: the close of the last producer ends
// the stream.  A pop of a merge reads the schedule, so each pop door takes a
// context that owns Nondet.  A producer parks on the count of room of its
// lane.  The consumer frees the cells of a lane only when it publishes the
// tail of that lane (the room of fixy/concurrent/MergeRing.h), and each
// publish notifies the count of its lane, on which at most one producer
// waits.  The close of the consumer wakes each parked producer.
//
// Channel can also be a lanes channel of fixy/concurrent/PermissionedChannel.h
// (the lanes form).  Its producer handles come from the pool too, and the
// producer end has close and no release: the close of a producer ends its
// lane.  Its order is a function of the items of the lanes, so a pop takes
// each context.
//
// The producers and the consumer use the channel on their threads at the same
// time by design.  Each part is private: the inner channel states
// synchronized{}, and the counts and the state of the consumer are atomic
// cells.  So the parked channel states synchronized{} (foundation/
// Transfer.h).
template <class Channel>
    requires ChannelOfForm<Channel, ChannelForm::wire> || ChannelOfForm<Channel, ChannelForm::merge>
          || ChannelOfForm<Channel, ChannelForm::lanes>
class[[= ::foundation::transfer::synchronized{}]] ParkedChannel : public ::foundation::Pinned<ParkedChannel<Channel>> {
public:
    using value_type = typename Channel::row_payload;
    using brand_type = typename Channel::brand_type;
    using whole_tag = typename Channel::whole_tag;
    using producer_tag = typename Channel::producer_tag;
    using consumer_tag = typename Channel::consumer_tag;
    static constexpr ChannelForm channel_form = Channel::channel_form;
    static constexpr std::size_t channel_capacity = Channel::channel_capacity;
    static constexpr LaneCount lane_count = Channel::lane_count;

    // The index of a count of room, which is the index of its lane in the
    // lanes form and in the merge form.  A wire has one count of room, and no
    // door of it takes a lane.
    using lane_index = ::foundation::core::Index<detail::parked_room_count_v<Channel>>;

    // True for the merge form.
    static constexpr bool is_merge = channel_form == ChannelForm::merge;
    // True for the lanes form.
    static constexpr bool is_lanes = channel_form == ChannelForm::lanes;
    // True for a form whose producer root lives in a pool, so a producer
    // handle holds a share and no token.
    static constexpr bool is_pooled = is_merge || is_lanes;

    // True when a pop door can take the context: each context for a wire and
    // for a lanes channel, and a context that owns Nondet for a merge, whose
    // pop reads the schedule.
    template <class Ctx>
    static constexpr bool pops_with =
        !is_merge || ::foundation::effects::CtxOwnsAllOf<Ctx, ::foundation::effects::Effect::Nondet>;

    // True when the push of the wire takes its item by move, as the push of a
    // wire of Box objects does.  Such a push gives a refused item back.
    static constexpr bool moves_its_items =
        !requires(typename Channel::ProducerEnd& end, value_type const& item) { end.try_push(item); };

    // The result of each push door.
    using push_result =
        ::foundation::core::Result<::foundation::core::Unit,
                                   std::conditional_t<moves_its_items, PushRefused<value_type>, PushRefusal>>;

    // A wire starts with no handle.  The caller keeps the two tokens.
    ParkedChannel() noexcept
        requires(!is_pooled)
    = default;

    // The pool of a merge or of a lanes channel parks the producer root, and
    // each producer handle holds one share of it.
    explicit ParkedChannel(::foundation::permissions::Permission<producer_tag, brand_type>&& producer_root) noexcept
        requires is_merge
        : inner_{std::move(producer_root)} {}

    // A parked lanes channel comes only from mint_lanes_channel, as a plain
    // lanes channel does, and the key of the mint gives the key of the inner
    // channel.
    ParkedChannel(LanesBuildKey<ParkedChannel> const& key,
                  ::foundation::permissions::Permission<producer_tag, brand_type>&& producer_root) noexcept
        requires is_lanes
        : inner_{key.inner(), std::move(producer_root)} {}

    // The channel that the parked channel holds, whose key the key of a
    // parked lanes channel gives.
    using inner_channel_type = Channel;

    // The share of the pool that a producer handle of a merge or of a lanes
    // channel holds.  Only the lanes form names it in a door.
    using producer_share = ::foundation::permissions::SharedPermissionGuard<producer_tag, brand_type>;

    // The token of one lane of a parked lanes channel (the lanes form): the
    // parked channel and the token of the same lane of the inner channel.
    // Only the parked channel mints one, from a token of its own inner
    // channel, so the two name one channel.  A move moves the inner token,
    // which empties its source, and empties the parked channel of the source.
    //
    // A token owes a consume at its end: the producer door, or close(ctx).
    // An end with no door would end the lane through the inner token and
    // notify no one, and a consumer that parks on items while that lane is
    // the lane of its turn would never wake.  So the generic drop door and
    // end_unrun_body refuse a parked token at compile time.  The lend of the
    // parked channel does not refuse (lend_producer), so no refusal path of
    // the producer door ends a body that holds a token.  The class stands in
    // each form, and only the lanes form mints one.
    class[[= ::foundation::linear::linear{}]][[= ::foundation::linear::owes_consume{}]]
         [[= ::foundation::linear::authority{}]][[= ::foundation::transfer::not_shareable{}]] LaneToken final {
        using inner_token = typename Channel::LaneToken;

        // The parked channel of the token, and no channel after a move
        // (foundation/ChannelBinding.h).
        ::foundation::ChannelBinding<ParkedChannel> channel_;
        inner_token inner_;

        [[nodiscard]] LaneToken(ParkedChannel& channel, inner_token&& inner) noexcept
            : channel_{channel, ::foundation::BindingKey<ParkedChannel>{}}, inner_{static_cast<inner_token&&>(inner)} {}
        friend class ParkedChannel;

        // The parked channel of the token, for the producer door and the
        // close.  The inner token of a token that a move emptied is empty too,
        // and the lend of the producer door ends the process on it first.
        [[nodiscard]] ParkedChannel& channel_of_() const noexcept { return *channel_; }

        // The inner token, for the producer door of the inner channel.  The
        // call ends the token.
        [[nodiscard]] inner_token take_inner_() && noexcept {
            channel_.unbind();
            return static_cast<inner_token&&>(inner_);
        }

    public:
        using channel_type = ParkedChannel;

        LaneToken(LaneToken const&) = delete("a lane token is the authority of the one producer of its lane, and a "
                                             "copy would give a second producer");
        LaneToken& operator=(LaneToken const&) = delete("a lane token names one lane of one channel for its life");
        [[nodiscard]] LaneToken(LaneToken&&) noexcept = default;
        LaneToken& operator=(LaneToken&&) = delete("a lane token names one lane of one channel for its life");
        ~LaneToken() = default;

        // The lane of the token.
        [[nodiscard]] constexpr lane_index lane() const noexcept { return inner_.lane(); }

        // Ends the lane of a token that opens no producer, and then notifies
        // items, as the close of a producer does, so a consumer that parks on
        // the lane of its turn reads the end.  The inner token ends the lane
        // at its end.
        template <class Ctx>
            requires ::fixy::futex::CtxMayUseFutex<Ctx>
        void close(Ctx const& ctx) && noexcept {
            ParkedChannel& channel = channel_of_();
            channel_.unbind();
            ::foundation::linear::drop(static_cast<inner_token&&>(inner_));
            channel.items_.notify_one(ctx);
        }
    };
    using lane_token = LaneToken;

    // The first set of the lane tokens, one for each lane, for the parts of
    // mint_lanes_channel: each token of the inner set in a parked token.
    [[nodiscard]] auto first_lane_tokens_(LanesBuildKey<ParkedChannel> const& key) noexcept
        requires is_lanes
    {
        auto [... inner] = inner_.first_lane_tokens_(key.inner());
        return lane_tokens_t<ParkedChannel>{LaneToken{*this, static_cast<typename Channel::LaneToken&&>(inner)}...};
    }

    // The key of the constructor of a parked handle (shape).  It holds the
    // end that a claim door opened.  Only the parked channel builds a key, and
    // each claim door takes the key of the frame doors, so only a frame door
    // builds a parked handle.  The constructor of the handle takes the end out
    // of the key.  A key does not copy, and the seal closes the byte routes to
    // a key.  It moves, so it is linear by its end, and no door ends a key
    // that holds its end: the end owes a consume.
    template <class End>
    class HandleKey final {
        End end_;
        [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};

        explicit HandleKey(End&& end) noexcept : end_{std::move(end)} {}

        friend class ParkedChannel;
        template <class, ::foundation::brand::IsBrand>
        friend class ParkedProducerHandle;
        template <class, ::foundation::brand::IsBrand>
        friend class ParkedConsumerHandle;

    public:
        HandleKey(HandleKey const&) = delete("a key of a parked handle lives for one build of a handle");
        HandleKey& operator=(HandleKey const&) = delete("a key of a parked handle lives for one build of a handle");
        HandleKey(HandleKey&&) noexcept = default;
        HandleKey& operator=(HandleKey&&) = delete("a key of a parked handle lives for one build of a handle");
        ~HandleKey() = default;
    };

    class [[nodiscard]][[= ::foundation::linear::linear{}]][[= ::foundation::linear::owes_consume{}]] ProducerEnd
        : private ::fixy::detail::ConsumeTracker<::foundation::algebra::lattices::QttGrade::One, ProducerEnd> {
        typename Channel::ProducerEnd inner_;
        ::foundation::core::Ref<ParkedChannel, typename Channel::brand_type> channel_;

        [[nodiscard]] ProducerEnd(typename Channel::ProducerEnd&& inner, ParkedChannel& channel) noexcept
            : inner_{std::move(inner)}, channel_{::foundation::core::to(channel)} {}
        friend class ParkedChannel;

    public:
        using brand_type = typename Channel::brand_type;
        using value_type = typename Channel::row_payload;
        // The channel that the end names, and its identity below, are those of
        // the inner end (stages).
        using channel_type = typename Channel::ProducerEnd::channel_type;
        static constexpr ChannelForm channel_form = Channel::channel_form;
        static constexpr std::size_t channel_capacity = Channel::channel_capacity;
        // A push touches the lines of the inner push and the line of the count
        // that it notifies.
        static constexpr std::size_t per_call_working_set =
            saturating_ws_add(Channel::ProducerEnd::per_call_working_set, sizeof(EventCount));

        ProducerEnd(ProducerEnd const&) = delete("a parked producer end owns the producer token");
        ProducerEnd& operator=(ProducerEnd const&) = delete("a parked producer end owns the producer token");
        [[nodiscard]] ProducerEnd(ProducerEnd&&) noexcept = default;
        ProducerEnd& operator=(ProducerEnd&&) = delete("a parked producer end binds to one channel for its life");
        ~ProducerEnd() = default;

        // The identity of the channel instance of the end (stages).
        [[nodiscard]] constexpr ::foundation::ChannelIdentity<channel_type> channel_identity() const noexcept {
            return inner_.channel_identity();
        }

        // Pushes item, and notifies items when the ring took it.  The error
        // tells a full ring from a consumer that closed.  A wire of values
        // takes the item by reference to const, so the caller keeps it.
        template <class Ctx>
            requires ::fixy::futex::CtxMayUseFutex<Ctx> && (!moves_its_items)
        [[nodiscard]] push_result try_push(Ctx const& ctx, value_type const& item) noexcept {
            static constexpr ::foundation::core::Site here{__FILE__, __LINE__, __PRETTY_FUNCTION__};
            this->require_live(::foundation::core::OracleKind::parked_end_used_after_consume, here);
            auto attempt = [this, &item]() noexcept { return inner_.try_push(item); };
            PushRefusal why = PushRefusal::Full;
            if (push_once_(*channel_, ctx, attempt, why)) [[likely]]
                return ::foundation::core::Unit{};
            return ::foundation::core::err(why);
        }

        // As try_push of a wire of values, for a wire that moves its items:
        // the refusal gives the item back.
        template <class Ctx>
            requires ::fixy::futex::CtxMayUseFutex<Ctx> && moves_its_items
        [[nodiscard]] push_result try_push(Ctx const& ctx, value_type&& item) noexcept {
            static constexpr ::foundation::core::Site here{__FILE__, __LINE__, __PRETTY_FUNCTION__};
            this->require_live(::foundation::core::OracleKind::parked_end_used_after_consume, here);
            ::foundation::core::Option<value_type> refused = inner_.try_push(std::move(item));
            if (refused.is_none()) [[likely]] {
                channel_->items_.notify_one(ctx);
                return ::foundation::core::Unit{};
            }
            return refuse_owner_(std::move(refused), channel_->refusal_of_full_());
        }

        // Pushes item, and waits by Policy while the ring is full: Spin spins,
        // and SpinThenPark spins for its budget and then parks on room.  The
        // condition of the wait is a push, or the close of the consumer, so
        // the call ends with ConsumerGone when the consumer closes.
        template <WaitPolicy Policy, class Ctx>
            requires CtxFitsWaitPolicy<Ctx, Policy> && ::fixy::futex::CtxMayUseFutex<Ctx> && (!moves_its_items)
        [[nodiscard]] push_result push_waiting(Ctx const& ctx, value_type const& item) noexcept {
            static constexpr ::foundation::core::Site here{__FILE__, __LINE__, __PRETTY_FUNCTION__};
            this->require_live(::foundation::core::OracleKind::parked_end_used_after_consume, here);
            auto attempt = [this, &item]() noexcept { return inner_.try_push(item); };
            PushRefusal why = PushRefusal::Full;
            if (push_waiting_<Policy>(*channel_, room_(), ctx, attempt, why)) [[likely]]
                return ::foundation::core::Unit{};
            return ::foundation::core::err(why);
        }

        // As push_waiting of a wire of values, for a wire that moves its
        // items: the refusal gives the item back.
        template <WaitPolicy Policy, class Ctx>
            requires CtxFitsWaitPolicy<Ctx, Policy> && ::fixy::futex::CtxMayUseFutex<Ctx> && moves_its_items
        [[nodiscard]] push_result push_waiting(Ctx const& ctx, value_type&& item) noexcept {
            static constexpr ::foundation::core::Site here{__FILE__, __LINE__, __PRETTY_FUNCTION__};
            this->require_live(::foundation::core::OracleKind::parked_end_used_after_consume, here);
            ::foundation::core::Option<value_type> refused = inner_.try_push(std::move(item));
            if (refused.is_none()) [[likely]] {
                channel_->items_.notify_one(ctx);
                return ::foundation::core::Unit{};
            }
            return push_refused_<Policy>(ctx, std::move(refused));
        }

        // As push_waiting, but the wait ends at deadline with
        // PushRefusal::Full.  A deadline needs the park, so Policy parks.
        template <WaitPolicy Policy, class Ctx>
            requires CtxFitsWaitPolicy<Ctx, Policy> && (Policy::should_park)
                  && ::fixy::futex::CtxMayUseFutex<Ctx> && (!moves_its_items)
        [[nodiscard]] push_result push_waiting_until(Ctx const& ctx, value_type const& item,
                                                     ::fixy::futex::Deadline const& deadline) noexcept {
            static constexpr ::foundation::core::Site here{__FILE__, __LINE__, __PRETTY_FUNCTION__};
            this->require_live(::foundation::core::OracleKind::parked_end_used_after_consume, here);
            auto attempt = [this, &item]() noexcept { return inner_.try_push(item); };
            PushRefusal why = PushRefusal::Full;
            if (push_waiting_<Policy>(*channel_, room_(), ctx, attempt, why, deadline)) [[likely]]
                return ::foundation::core::Unit{};
            return ::foundation::core::err(why);
        }

        // As push_waiting_until of a wire of values, for a wire that moves its
        // items: the refusal gives the item back.
        template <WaitPolicy Policy, class Ctx>
            requires CtxFitsWaitPolicy<Ctx, Policy> && (Policy::should_park)
                  && ::fixy::futex::CtxMayUseFutex<Ctx> && moves_its_items
        [[nodiscard]] push_result push_waiting_until(Ctx const& ctx, value_type&& item,
                                                     ::fixy::futex::Deadline const& deadline) noexcept {
            static constexpr ::foundation::core::Site here{__FILE__, __LINE__, __PRETTY_FUNCTION__};
            this->require_live(::foundation::core::OracleKind::parked_end_used_after_consume, here);
            ::foundation::core::Option<value_type> refused = inner_.try_push(std::move(item));
            if (refused.is_none()) [[likely]] {
                channel_->items_.notify_one(ctx);
                return ::foundation::core::Unit{};
            }
            return push_refused_<Policy>(ctx, std::move(refused), deadline);
        }

        // Ends the stream, and then notifies items, so a consumer that parks
        // after its last receive reads the end.  A producer of a lanes channel
        // ends its lane, and the consumer that waits for the lane of its turn
        // then reads the end of it.
        template <class Ctx>
            requires ::fixy::futex::CtxMayUseFutex<Ctx>
        void close(Ctx const& ctx) && noexcept {
            static constexpr ::foundation::core::Site here{__FILE__, __LINE__, __PRETTY_FUNCTION__};
            this->mark_consumed(here);
            std::move(inner_).close();
            channel_->items_.notify_one(ctx);
        }

        // Gives the token back and keeps the stream open.  No condition of a
        // wait changes, so the door notifies nothing.  A producer of a merge or
        // of a lanes channel holds a share of the pool and no token, so it has
        // no release.
        [[nodiscard]] ::foundation::permissions::Permission<producer_tag, brand_type> release() && noexcept
            requires(!is_pooled)
        {
            static constexpr ::foundation::core::Site here{__FILE__, __LINE__, __PRETTY_FUNCTION__};
            this->mark_consumed(here);
            return std::move(inner_).release();
        }

        // The lane of the producer of a lanes channel, or the lane that the
        // producer of a merge claimed.
        [[nodiscard]] lane_index lane() const noexcept
            requires is_pooled
        {
            return inner_.lane();
        }

    private:
        // The count of room on which this producer parks: the count of its
        // lane, or the one count of a wire.
        [[nodiscard]] EventCount& room_() const noexcept {
            if constexpr (is_pooled) {
                return channel_->rooms_.at(inner_.lane());
            } else {
                return channel_->rooms_.at(::foundation::core::index<0>());
            }
        }

        // One push of an item that moves: the ring takes the item of pending,
        // or gives it back into pending.  True when pending holds no item after
        // the push, because the ring took it.  A pending with no item holds
        // nothing to push, so the push of it is done.
        [[nodiscard]] bool push_pending_(::foundation::core::Option<value_type>& pending) noexcept {
            CRUCIBLE_LET_ELSE(item, pending.take(), true);
            pending = inner_.try_push(std::move(item));
            return pending.is_none();
        }

        // The two bodies below hold the notify of items of the push doors of a
        // wire of values, and of the waits of a wire that moves its items.  A
        // push that moves its item pushes one time in its door, and only a
        // refused push goes to the wait (push_refused_).  A body gives true
        // when the ring took the item, and it writes the reason of a refusal
        // into why.  Each door then builds its result in its own two arms, so
        // a push that the ring took returns a constant, as a door with its own
        // body does.  A body that gives a result or an optional reason makes
        // GCC build the result at the join of the arms, which adds
        // instructions to that path.

        // The push of a value with no wait: attempt pushes one time, and a push
        // that the ring took notifies items of channel.  A refusal writes Full,
        // or ConsumerGone when the consumer closed.  The body is static, so the
        // end reaches it only through attempt, and no argument names the end
        // a second time.
        template <class Ctx, class Attempt>
        [[nodiscard]] static bool push_once_(ParkedChannel& channel, Ctx const& ctx, Attempt& attempt,
                                             PushRefusal& why) noexcept {
            if (attempt()) [[likely]] {
                channel.items_.notify_one(ctx);
                return true;
            }
            why = channel.refusal_of_full_();
            return false;
        }

        // The wait of each door that waits: attempt pushes, by Policy, until
        // the ring takes the item, the consumer closes, or the deadline in
        // bound passes.  The wait parks on room, the count of room of the end.
        // A push that the ring took notifies items of channel.  A refusal
        // writes ConsumerGone at a close, and Full at the deadline.  The body
        // is static, as push_once_ is.
        template <WaitPolicy Policy, class Ctx, class Attempt, class... Bound>
        [[nodiscard]] static bool push_waiting_(ParkedChannel& channel, EventCount& room, Ctx const& ctx,
                                                Attempt& attempt, PushRefusal& why, Bound const&... bound) noexcept {
            bool is_pushed = false;
            auto condition = [&attempt, &is_pushed, &channel]() noexcept {
                is_pushed = attempt();
                return is_pushed || channel.is_consumer_gone_();
            };
            PushRefusal refusal = PushRefusal::ConsumerGone;
            if constexpr (sizeof...(Bound) == 0) {
                wait_for<Policy>(ctx, room, condition);
            } else if (wait_for<Policy>(ctx, room, condition, bound...) == EventWaitEnd::deadline_passed) {
                refusal = PushRefusal::Full;
            }
            if (!is_pushed) {
                why = refusal;
                return false;
            }
            channel.items_.notify_one(ctx);
            return true;
        }

        // The wait of a push that moves its item, after a first push that the
        // full ring refused: pending holds the item.  The call is out of line,
        // so a push that the ring takes at once holds no code of the wait and
        // no end of an item that it does not hold.
        template <WaitPolicy Policy, class Ctx, class... Bound>
        [[nodiscard]] CRUCIBLE_COLD push_result push_refused_(Ctx const& ctx,
                                                              ::foundation::core::Option<value_type> pending,
                                                              Bound const&... bound) noexcept {
            auto attempt = [this, &pending]() noexcept { return push_pending_(pending); };
            PushRefusal why = PushRefusal::Full;
            if (push_waiting_<Policy>(*channel_, room_(), ctx, attempt, why, bound...)) {
                return ::foundation::core::Unit{};
            }
            return refuse_owner_(std::move(pending), why);
        }

        // The result of a push door of a wire that moves its items, from the
        // item that pending still holds: the item back to the caller with the
        // reason, or Unit when pending holds no item, because the ring took it.
        [[nodiscard]] static push_result refuse_owner_(::foundation::core::Option<value_type> pending,
                                                       PushRefusal why) noexcept {
            CRUCIBLE_LET_ELSE(item, std::move(pending), ::foundation::core::Unit{});
            return ::foundation::core::err(PushRefused<value_type>{std::move(item), why});
        }
    };

    class [[nodiscard]][[= ::foundation::linear::linear{}]][[= ::foundation::linear::owes_consume{}]] ConsumerEnd
        : private ::fixy::detail::ConsumeTracker<::foundation::algebra::lattices::QttGrade::One, ConsumerEnd> {
        typename Channel::ConsumerEnd inner_;
        ::foundation::core::Ref<ParkedChannel, typename Channel::brand_type> channel_;

        [[nodiscard]] ConsumerEnd(typename Channel::ConsumerEnd&& inner, ParkedChannel& channel) noexcept
            : inner_{std::move(inner)}, channel_{::foundation::core::to(channel)} {}
        friend class ParkedChannel;

    public:
        using brand_type = typename Channel::brand_type;
        using value_type = typename Channel::row_payload;
        // The channel that the end names, and its identity below, are those of
        // the inner end (stages).
        using channel_type = typename Channel::ConsumerEnd::channel_type;
        static constexpr ChannelForm channel_form = Channel::channel_form;
        static constexpr std::size_t channel_capacity = Channel::channel_capacity;
        // A pop touches the lines of the inner pop and the line of the count
        // that it notifies.
        static constexpr std::size_t per_call_working_set =
            saturating_ws_add(Channel::ConsumerEnd::per_call_working_set, sizeof(EventCount));

        ConsumerEnd(ConsumerEnd const&) = delete("a parked consumer end owns the consumer token");
        ConsumerEnd& operator=(ConsumerEnd const&) = delete("a parked consumer end owns the consumer token");
        [[nodiscard]] ConsumerEnd(ConsumerEnd&&) noexcept = default;
        ConsumerEnd& operator=(ConsumerEnd&&) = delete("a parked consumer end binds to one channel for its life");
        ~ConsumerEnd() = default;

        // The identity of the channel instance of the end (stages).
        [[nodiscard]] constexpr ::foundation::ChannelIdentity<channel_type> channel_identity() const noexcept {
            return inner_.channel_identity();
        }

        // The oldest item, or no value when the ring is empty.  A pop that
        // takes an item notifies room.
        template <class Ctx>
            requires ::fixy::futex::CtxMayUseFutex<Ctx> && pops_with<Ctx>
        [[nodiscard]] ::foundation::core::Option<value_type> try_pop(Ctx const& ctx) noexcept {
            static constexpr ::foundation::core::Site here{__FILE__, __LINE__, __PRETTY_FUNCTION__};
            this->require_live(::foundation::core::OracleKind::parked_end_used_after_consume, here);
            ::foundation::core::Option<value_type> popped = pop_(ctx);
            if (popped.is_some()) notify_room_of_item_(ctx);
            return popped;
        }

        // The oldest item, NoItem::Empty, or NoItem::Closed after the last
        // item of a closed channel.  A receive that takes an item notifies
        // room.
        template <class Ctx>
            requires ::fixy::futex::CtxMayUseFutex<Ctx> && pops_with<Ctx>
        [[nodiscard]] ::foundation::core::Result<value_type, NoItem> try_receive(Ctx const& ctx) noexcept {
            static constexpr ::foundation::core::Site here{__FILE__, __LINE__, __PRETTY_FUNCTION__};
            this->require_live(::foundation::core::OracleKind::parked_end_used_after_consume, here);
            ::foundation::core::Result<value_type, NoItem> received = receive_(ctx);
            if (received.is_ok()) notify_room_of_item_(ctx);
            return received;
        }

        // The oldest item, or NoItem::Closed after the last item.  While the
        // ring is empty and the stream is open, the call waits by Policy on
        // items.  A receive that takes an item notifies room.
        template <WaitPolicy Policy, class Ctx>
            requires CtxFitsWaitPolicy<Ctx, Policy> && ::fixy::futex::CtxMayUseFutex<Ctx> && pops_with<Ctx>
        [[nodiscard]] ::foundation::core::Result<value_type, NoItem> receive_waiting(Ctx const& ctx) noexcept {
            static constexpr ::foundation::core::Site here{__FILE__, __LINE__, __PRETTY_FUNCTION__};
            this->require_live(::foundation::core::OracleKind::parked_end_used_after_consume, here);
            ::foundation::core::Result<value_type, NoItem> received = receive_(ctx);
            if (received.is_ok()) {
                notify_room_of_item_(ctx);
                return received;
            }
            return receive_after_wait_<Policy>(ctx);
        }

        // As receive_waiting, but the wait ends at deadline with
        // NoItem::Empty.  A deadline needs the park, so Policy parks.  The
        // condition holds only after a receive that gives an item or the end,
        // and it stores that receive in got.  So a wait that passed its
        // deadline left got with no receive, and got alone tells the result.
        template <WaitPolicy Policy, class Ctx>
            requires CtxFitsWaitPolicy<Ctx, Policy> && (Policy::should_park)
                  && ::fixy::futex::CtxMayUseFutex<Ctx> && pops_with<Ctx>
        [[nodiscard]] ::foundation::core::Result<value_type, NoItem>
        receive_waiting_until(Ctx const& ctx, ::fixy::futex::Deadline const& deadline) noexcept {
            static constexpr ::foundation::core::Site here{__FILE__, __LINE__, __PRETTY_FUNCTION__};
            this->require_live(::foundation::core::OracleKind::parked_end_used_after_consume, here);
            ::foundation::core::Option<::foundation::core::Result<value_type, NoItem>> got{::foundation::core::none};
            static_cast<void>(wait_for<Policy>(
                ctx, channel_->items_, [this, &ctx, &got]() noexcept { return has_received_(ctx, got); }, deadline));
            ::foundation::core::Result<value_type, NoItem> received =
                std::move(got).value_or(::foundation::core::err(NoItem::Empty));
            if (received.is_ok()) notify_room_of_item_(ctx);
            return received;
        }

        // Waits by Policy on items until the ring holds an item or the stream
        // is closed, or until deadline.  The call takes no item, so the caller
        // can do other work between the end of the wait and the pop, such as a
        // job of a mailbox that notifies no count.  The result is
        // deadline_passed when the ring is still empty and the stream is still
        // open.  A lanes channel waits for an item of the lane of its turn or
        // for the end of the stream, and it publishes its tails before it waits
        // (the lanes form).  A merge reads a snapshot of its lanes, which counts
        // the deferred pops of the lane of its cursor as items.  A receive with
        // no item publishes each tail, so after such a receive the snapshot
        // counts only items, and after a receive that took an item the wait
        // can end at once (the room of fixy/concurrent/MergeRing.h).  A
        // deadline needs the park, so Policy parks.  The call is out of line,
        // so its caller holds no code of the wait.
        template <WaitPolicy Policy, class Ctx>
            requires CtxFitsWaitPolicy<Ctx, Policy> && (Policy::should_park) && ::fixy::futex::CtxMayUseFutex<Ctx>
        [[nodiscard]] CRUCIBLE_COLD EventWaitEnd wait_for_item_until(Ctx const& ctx,
                                                                     ::fixy::futex::Deadline const& deadline) noexcept {
            static constexpr ::foundation::core::Site here{__FILE__, __LINE__, __PRETTY_FUNCTION__};
            this->require_live(::foundation::core::OracleKind::parked_end_used_after_consume, here);
            if constexpr (is_lanes) {
                return wait_for<Policy>(
                    ctx, channel_->items_,
                    [this, &ctx]() noexcept { return inner_.is_next_ready(wake_lane_producer_(ctx)); }, deadline);
            } else {
                ::foundation::effects::cap::Nondet const nondet =
                    ::foundation::effects::extract_bare_from_ctx<::foundation::effects::Effect::Nondet>(ctx);
                return wait_for<Policy>(
                    ctx, channel_->items_,
                    [this, nondet]() noexcept { return !inner_.empty_approx(nondet) || inner_.is_closed(); }, deadline);
            }
        }

        // True when the stream ended, with acquire order.
        [[nodiscard]] bool is_closed() const noexcept { return inner_.is_closed(); }

        // Ends the consumer: stores that the consumer is gone, ends the end of
        // the wire, and then wakes each waiter of each count of room.
        template <class Ctx>
            requires ::fixy::futex::CtxMayUseFutex<Ctx>
        void close(Ctx const& ctx) && noexcept {
            static constexpr ::foundation::core::Site here{__FILE__, __LINE__, __PRETTY_FUNCTION__};
            this->mark_consumed(here);
            ParkedChannel& channel = *channel_;
            channel.consumer_gone_.store_release(true);
            ::foundation::linear::drop(std::move(inner_));
            channel.rooms_.notify_each(ctx);
        }

        // Gives the token back and keeps the stream, so a later consumer of the
        // token can open the channel again.  No condition of a wait changes, so
        // the door notifies nothing: a producer that parks on a full ring waits
        // for the pop of the next consumer.
        [[nodiscard]] ::foundation::permissions::Permission<consumer_tag, brand_type> release() && noexcept {
            static constexpr ::foundation::core::Site here{__FILE__, __LINE__, __PRETTY_FUNCTION__};
            this->mark_consumed(here);
            return std::move(inner_).release();
        }

    private:
        // The notify of room after a receive that took an item.  A lanes channel
        // and a merge notify in their receive, at each publish of a tail, so
        // their notify here does nothing.
        template <class Ctx>
        [[gnu::always_inline]] void notify_room_of_item_(Ctx const& ctx) noexcept {
            if constexpr (!is_pooled) {
                channel_->rooms_.at(::foundation::core::index<0>()).notify_one(ctx);
            } else {
                static_cast<void>(ctx);
            }
        }

        // The callable that a receive of a lanes channel or of a merge calls
        // after it published the tail of a lane: it notifies the count of room
        // of that lane, on which at most one producer waits.
        template <class Ctx>
        [[nodiscard]] auto wake_lane_producer_(Ctx const& ctx) noexcept {
            return [this, &ctx](lane_index lane) noexcept { channel_->rooms_.at(lane).notify_one(ctx); };
        }

        // The pop and the receive of the inner end.  The pop of a merge reads
        // the schedule, so it takes the tag of Nondet from the context, and the
        // pop of a wire and of a lanes channel takes none.
        template <class Ctx>
        [[nodiscard]] ::foundation::core::Option<value_type> pop_(Ctx const& ctx) noexcept {
            if constexpr (is_merge) {
                return inner_
                    .try_receive_freeing(
                        ::foundation::effects::extract_bare_from_ctx<::foundation::effects::Effect::Nondet>(ctx),
                        wake_lane_producer_(ctx))
                    .ok();
            } else if constexpr (is_lanes) {
                return inner_.try_receive_freeing(wake_lane_producer_(ctx)).ok();
            } else {
                static_cast<void>(ctx);
                return inner_.try_pop();
            }
        }

        template <class Ctx>
        [[nodiscard]] ::foundation::core::Result<value_type, NoItem> receive_(Ctx const& ctx) noexcept {
            if constexpr (is_merge) {
                return inner_.try_receive_freeing(
                    ::foundation::effects::extract_bare_from_ctx<::foundation::effects::Effect::Nondet>(ctx),
                    wake_lane_producer_(ctx));
            } else if constexpr (is_lanes) {
                return inner_.try_receive_freeing(wake_lane_producer_(ctx));
            } else {
                static_cast<void>(ctx);
                return inner_.try_receive();
            }
        }

        // The condition of a wait of the consumer: a receive that gives an
        // item or the end.
        template <class Ctx>
        [[nodiscard]] bool
        has_received_(Ctx const& ctx,
                      ::foundation::core::Option<::foundation::core::Result<value_type, NoItem>>& got) noexcept {
            ::foundation::core::Result<value_type, NoItem> received = receive_(ctx);
            if (received.is_err_and([](NoItem why) noexcept { return why == NoItem::Empty; })) return false;
            got = ::foundation::core::Option<::foundation::core::Result<value_type, NoItem>>::some(std::move(received));
            return true;
        }

        // The wait of receive_waiting, after a first receive that found no
        // item.  The call is out of line, so a receive that finds an item at
        // once holds no code of the wait.  The wait ends after a receive that
        // gives an item or the end, and got holds that receive.  A got with
        // no receive gives NoItem::Empty, the answer of a receive that found
        // no item.
        template <WaitPolicy Policy, class Ctx>
        [[nodiscard]] CRUCIBLE_COLD ::foundation::core::Result<value_type, NoItem>
        receive_after_wait_(Ctx const& ctx) noexcept {
            ::foundation::core::Option<::foundation::core::Result<value_type, NoItem>> got{::foundation::core::none};
            wait_for<Policy>(ctx, channel_->items_, [this, &ctx, &got]() noexcept { return has_received_(ctx, got); });
            ::foundation::core::Result<value_type, NoItem> received =
                std::move(got).value_or(::foundation::core::err(NoItem::Empty));
            if (received.is_ok()) notify_room_of_item_(ctx);
            return received;
        }
    };

    // The handles that the frame doors of fixy/concurrent/
    // PermissionedChannel.h give a body on the scope brand Scope.
    template <::foundation::brand::IsBrand Scope>
    using producer_handle = ParkedProducerHandle<ParkedChannel, Scope>;
    template <::foundation::brand::IsBrand Scope>
    using consumer_handle = ParkedConsumerHandle<ParkedChannel, Scope>;

    // The claim doors of the ends.  Each takes the key of the frame doors and
    // gives it to the door of the wire, so only a frame door opens an end.
    // The end comes in the key of a parked handle, which only this channel
    // builds.
    [[nodiscard]] HandleKey<ProducerEnd>
    producer(ChannelFrameKey const& key,
             ::foundation::permissions::Permission<producer_tag, brand_type>&& token) noexcept
        requires(!is_pooled)
    {
        return HandleKey<ProducerEnd>{ProducerEnd{inner_.producer(key, std::move(token)), *this}};
    }

    // The producer door of a merge.  It lends a share of the pool and claims a
    // lane, as the door of the inner merge does.  It gives no value while the
    // producer root is out of the pool or while each lane is claimed.  The
    // lane comes from the race of the claims, so the door takes the tag of
    // Nondet, as the door of the merge does.
    [[nodiscard]] ::foundation::core::Option<HandleKey<ProducerEnd>>
    producer(ChannelFrameKey const& key, ::foundation::effects::cap::Nondet nondet) noexcept
        requires is_merge
    {
        CRUCIBLE_TRY(lent, inner_.producer(key, nondet));
        return ::foundation::core::Option<HandleKey<ProducerEnd>>::some(
            HandleKey<ProducerEnd>{ProducerEnd{std::move(lent), *this}});
    }

    // The lend of the producer door of a parked lanes channel: the lend of the
    // inner channel for the inner token (the lanes form).  The inner door
    // ends the process on a token that a move emptied.  The pool refuses a
    // lend only while its producer root is out, and no door of the parked
    // channel takes the root out: the inner channel is a private member, and
    // its root doors (try_withdraw_producer_root, claim_producer_root_at_rest,
    // claim_drain, with_recombined_access) have no caller here.  So the lend
    // gives the share itself, and the producer door of a parked token has no
    // refusal (LaneLendCanRefuse of fixy/concurrent/PermissionedChannel.h).
    // The expect states that fact, and its test is the test of the out bit
    // that the lend of the pool makes anyway.
    [[nodiscard]] static producer_share lend_producer(ChannelFrameKey const& key,
                                                      ::foundation::effects::cap::Nondet nondet,
                                                      LaneToken const& token) noexcept
        requires is_lanes
    {
        ::foundation::core::Option<producer_share> lent = Channel::lend_producer(key, nondet, token.inner_);
        return std::move(lent).expect("the parked channel holds its producer root in its pool for its life, "
                                      "because no door of it takes the root out");
    }

    // The producer door of a parked lanes channel, after the lend: the end of
    // the inner channel for the inner token, in a parked end of the parked
    // channel of the token.  The token ends here.
    [[nodiscard]] static HandleKey<ProducerEnd> producer(ChannelFrameKey const& key, producer_share&& share,
                                                         LaneToken&& token) noexcept
        requires is_lanes
    {
        ParkedChannel& channel = token.channel_of_();
        return HandleKey<ProducerEnd>{ProducerEnd{
            Channel::producer(key, std::move(share), static_cast<LaneToken&&>(token).take_inner_()), channel}};
    }

    // The claim of the consumer role comes first, so a second live consumer
    // ends the process before the state changes.  Then the channel stores
    // that a consumer is there, before the handle exists.
    [[nodiscard]] HandleKey<ConsumerEnd>
    consumer(ChannelFrameKey const& key,
             ::foundation::permissions::Permission<consumer_tag, brand_type>&& token) noexcept {
        typename Channel::ConsumerEnd inner = inner_.consumer(key, std::move(token));
        consumer_gone_.store_release(false);
        return HandleKey<ConsumerEnd>{ConsumerEnd{std::move(inner), *this}};
    }

    [[nodiscard]] static constexpr std::size_t capacity() noexcept { return channel_capacity; }

    // True when the last producer ended the stream.  A snapshot for a test.
    [[nodiscard]] bool is_closed() const noexcept { return inner_.is_closed(); }

    // True when a producer is in the count of the waiters of room: it parks
    // on a full ring, or it is in the last test before the park.  The answer
    // changes with the threads, so the read takes the bare tag of Nondet.  A
    // test reads it to know that a producer waits before it changes the
    // condition of the wait.
    // A merge reads the count of each lane, so the answer tells that a
    // producer of some lane waits.  Complexity: linear in the lanes of a merge.
    [[nodiscard]] bool has_parked_producer(::foundation::effects::cap::Nondet nondet) const noexcept
        requires(!is_lanes)
    {
        if constexpr (is_merge) {
            for (lane_index const lane : ::foundation::core::IndexRange<detail::parked_room_count_v<Channel>>{}) {
                if (rooms_.at(lane).has_waiters(nondet)) return true;
            }
            return false;
        } else {
            return rooms_.at(::foundation::core::index<0>()).has_waiters(nondet);
        }
    }

    // As has_parked_producer, for the producer of one lane of a lanes channel
    // or of a merge.
    [[nodiscard]] bool has_parked_producer(::foundation::effects::cap::Nondet nondet, lane_index lane) const noexcept
        requires is_pooled
    {
        return rooms_.at(lane).has_waiters(nondet);
    }

    // True when a consumer is in the count of the waiters of items, as
    // has_parked_producer is for the producer.
    [[nodiscard]] bool has_parked_consumer(::foundation::effects::cap::Nondet nondet) const noexcept {
        return items_.has_waiters(nondet);
    }

private:
    // The refusal of a push that found the ring full: ConsumerGone when the
    // consumer closed, with acquire order after the failed push.
    [[nodiscard]] PushRefusal refusal_of_full_() const noexcept {
        return is_consumer_gone_() ? PushRefusal::ConsumerGone : PushRefusal::Full;
    }

    [[nodiscard]] bool is_consumer_gone_() const noexcept { return consumer_gone_.load_acquire(); }

    Channel inner_;
    EventCount items_{};
    // The counts of room (the lanes form): one for each lane of a lanes
    // channel, and one for each other form.
    EventCountRow<detail::parked_room_count_v<Channel>> rooms_{};
    // The close of the consumer stores true, and the open of a consumer
    // stores false.  A release stores nothing, because the stream stays.  A
    // channel starts with no consumer yet, which is not a consumer that ended,
    // so it starts false: a push that finds the ring full before the first
    // consumer opens parks, and the first pop of that consumer wakes it.
    alignas(64)::foundation::core::Atomic<bool> consumer_gone_{false};
};

// The producer handle of a frame of a parked channel, on the scope brand of
// one call of a frame door, as ProducerHandle of fixy/concurrent/
// PermissionedChannel.h is for a plain channel.  The constructor takes the
// end out of a key of a parked handle, and only a claim door of ParkedChannel
// builds a key.  Each claim door takes the key of the frame doors, so only
// build_handle_ of that key has a key to give here.
template <class Channel, ::foundation::brand::IsBrand Scope>
class [[nodiscard]][[= ::foundation::linear::linear{}]][[= ::foundation::linear::owes_consume{}]] ParkedProducerHandle
    : private Channel::ProducerEnd {
    using End = typename Channel::ProducerEnd;

public:
    [[nodiscard]] explicit ParkedProducerHandle(typename Channel::template HandleKey<End>&& key) noexcept
        : End{std::move(key.end_)} {}

    using brand_type = typename End::brand_type;
    using value_type = typename End::value_type;
    using channel_type = typename End::channel_type;
    using scope_type = Scope;
    static constexpr ChannelForm channel_form = End::channel_form;
    static constexpr std::size_t channel_capacity = End::channel_capacity;
    static constexpr std::size_t per_call_working_set = End::per_call_working_set;

    [[nodiscard]] ParkedProducerHandle(ParkedProducerHandle&&) noexcept = default;
    ParkedProducerHandle(ParkedProducerHandle const&) = delete("a parked producer handle owns the producer token");
    ParkedProducerHandle&
    operator=(ParkedProducerHandle const&) = delete("a parked producer handle owns the producer token");
    ParkedProducerHandle&
    operator=(ParkedProducerHandle&&) = delete("a parked producer handle binds to one channel for its life");
    ~ParkedProducerHandle() = default;

    [[nodiscard]] constexpr auto channel_identity() const noexcept { return End::channel_identity(); }

    // The push doors of a wire of values take the item by reference to const,
    // and the push doors of a wire that moves its items take it by move.
    template <class Ctx>
    [[nodiscard]] auto try_push(Ctx const& ctx, value_type const& item) noexcept
        requires requires(End& end) { end.try_push(ctx, item); }
    {
        return End::try_push(ctx, item);
    }

    template <class Ctx>
    [[nodiscard]] auto try_push(Ctx const& ctx, value_type&& item) noexcept
        requires(Channel::moves_its_items) && requires(End& end) { end.try_push(ctx, std::move(item)); }
    {
        return End::try_push(ctx, std::move(item));
    }

    template <WaitPolicy Policy, class Ctx>
    [[nodiscard]] auto push_waiting(Ctx const& ctx, value_type const& item) noexcept
        requires requires(End& end) { end.template push_waiting<Policy>(ctx, item); }
    {
        return End::template push_waiting<Policy>(ctx, item);
    }

    template <WaitPolicy Policy, class Ctx>
    [[nodiscard]] auto push_waiting(Ctx const& ctx, value_type&& item) noexcept
        requires(Channel::moves_its_items)
             && requires(End& end) { end.template push_waiting<Policy>(ctx, std::move(item)); }
    {
        return End::template push_waiting<Policy>(ctx, std::move(item));
    }

    template <WaitPolicy Policy, class Ctx>
    [[nodiscard]] auto push_waiting_until(Ctx const& ctx, value_type const& item,
                                          ::fixy::futex::Deadline const& deadline) noexcept
        requires requires(End& end) { end.template push_waiting_until<Policy>(ctx, item, deadline); }
    {
        return End::template push_waiting_until<Policy>(ctx, item, deadline);
    }

    template <WaitPolicy Policy, class Ctx>
    [[nodiscard]] auto push_waiting_until(Ctx const& ctx, value_type&& item,
                                          ::fixy::futex::Deadline const& deadline) noexcept
        requires(Channel::moves_its_items)
             && requires(End& end) { end.template push_waiting_until<Policy>(ctx, std::move(item), deadline); }
    {
        return End::template push_waiting_until<Policy>(ctx, std::move(item), deadline);
    }

    template <class Ctx>
    void close(Ctx const& ctx) && noexcept
        requires requires(End&& end) { static_cast<End&&>(end).close(ctx); }
    {
        static_cast<End&&>(*this).close(ctx);
    }

    // A producer of a merge or of a lanes channel holds a share of the pool and
    // no token, so its handle has no release.
    [[nodiscard]] auto release() && noexcept
        requires(!Channel::is_pooled)
    {
        return static_cast<End&&>(*this).release();
    }

    // The lane of the producer of a lanes channel, or the lane that the
    // producer of a merge claimed.
    [[nodiscard]] auto lane() const noexcept
        requires(Channel::is_pooled)
    {
        return End::lane();
    }
};

// The consumer handle of a frame of a parked channel, as ConsumerHandle of
// fixy/concurrent/PermissionedChannel.h is for a plain channel.  The
// constructor takes the end out of a key of a parked handle, for the reason
// of the producer handle.
template <class Channel, ::foundation::brand::IsBrand Scope>
class [[nodiscard]][[= ::foundation::linear::linear{}]][[= ::foundation::linear::owes_consume{}]] ParkedConsumerHandle
    : private Channel::ConsumerEnd {
    using End = typename Channel::ConsumerEnd;

public:
    [[nodiscard]] explicit ParkedConsumerHandle(typename Channel::template HandleKey<End>&& key) noexcept
        : End{std::move(key.end_)} {}

    using brand_type = typename End::brand_type;
    using value_type = typename End::value_type;
    using channel_type = typename End::channel_type;
    using scope_type = Scope;
    static constexpr ChannelForm channel_form = End::channel_form;
    static constexpr std::size_t channel_capacity = End::channel_capacity;
    static constexpr std::size_t per_call_working_set = End::per_call_working_set;

    [[nodiscard]] ParkedConsumerHandle(ParkedConsumerHandle&&) noexcept = default;
    ParkedConsumerHandle(ParkedConsumerHandle const&) = delete("a parked consumer handle owns the consumer token");
    ParkedConsumerHandle&
    operator=(ParkedConsumerHandle const&) = delete("a parked consumer handle owns the consumer token");
    ParkedConsumerHandle&
    operator=(ParkedConsumerHandle&&) = delete("a parked consumer handle binds to one channel for its life");
    ~ParkedConsumerHandle() = default;

    [[nodiscard]] constexpr auto channel_identity() const noexcept { return End::channel_identity(); }

    // A pop door of a merge takes a context that owns Nondet.  Each pop door
    // names that gate first (pops_with), so a refusal of a context names it.
    template <class Ctx>
    [[nodiscard]] auto try_pop(Ctx const& ctx) noexcept
        requires(Channel::template pops_with<Ctx>) && requires(End& end) { end.try_pop(ctx); }
    {
        return End::try_pop(ctx);
    }

    template <class Ctx>
    [[nodiscard]] auto try_receive(Ctx const& ctx) noexcept
        requires(Channel::template pops_with<Ctx>) && requires(End& end) { end.try_receive(ctx); }
    {
        return End::try_receive(ctx);
    }

    template <WaitPolicy Policy, class Ctx>
    [[nodiscard]] auto receive_waiting(Ctx const& ctx) noexcept
        requires(Channel::template pops_with<Ctx>) && requires(End& end) { end.template receive_waiting<Policy>(ctx); }
    {
        return End::template receive_waiting<Policy>(ctx);
    }

    template <WaitPolicy Policy, class Ctx>
    [[nodiscard]] auto receive_waiting_until(Ctx const& ctx, ::fixy::futex::Deadline const& deadline) noexcept
        requires(Channel::template pops_with<Ctx>)
             && requires(End& end) { end.template receive_waiting_until<Policy>(ctx, deadline); }
    {
        return End::template receive_waiting_until<Policy>(ctx, deadline);
    }

    template <WaitPolicy Policy, class Ctx>
    [[nodiscard]] EventWaitEnd wait_for_item_until(Ctx const& ctx, ::fixy::futex::Deadline const& deadline) noexcept
        requires requires(End& end) { end.template wait_for_item_until<Policy>(ctx, deadline); }
    {
        return End::template wait_for_item_until<Policy>(ctx, deadline);
    }

    [[nodiscard]] bool is_closed() const noexcept { return End::is_closed(); }

    template <class Ctx>
    void close(Ctx const& ctx) && noexcept
        requires requires(End&& end) { static_cast<End&&>(end).close(ctx); }
    {
        static_cast<End&&>(*this).close(ctx);
    }

    [[nodiscard]] auto release() && noexcept { return static_cast<End&&>(*this).release(); }
};

}  // namespace fixy::concurrent
