#pragma once

// A channel of the payloads of a carrier, behind the permissions of
// PermissionedChannel, in one of the forms of ChannelForm.  A cell of a ring
// holds only a trivially copyable value, and a payload such as a Box is no
// such value.  A carrier (PayloadCarrier) seals a payload into a cell and
// opens a cell into its payload.  CarrierChannel holds a PermissionedChannel
// of the same form over the cells of its carrier.  Each end of the carrier
// channel holds the end of the same role of the inner channel.  The frame
// doors of fixy/concurrent/PermissionedChannel.h open the ends and give each
// body a handle of its end, as they do for that channel.  The Box channel
// (PermissionedBoxChannel) is the carrier channel of the word of a Box
// (BoxWordCarrier).
//
// Owners
//     Each producer handle belongs to its producer thread, and the consumer
//     handle belongs to the consumer thread.  A push seals its payload into a
//     cell.  The ring writes the cell and then publishes it with a release
//     store: the head of the SPSC ring of a wire, or the head of the SPSC ring
//     of the lane of a merge.  A pop reads that store with an acquire
//     load before it reads the cell.  So the consumer sees each write to the
//     payload that its producer made before the push, and the payload of the
//     pop is the payload of the push.
//
// Cells
//     A cell leaves the channel only as a payload.  A push that finds the
//     ring full opens its own cell, which the ring did not copy, and gives its
//     payload back in the Option of its result, so no payload is lost.  A push
//     that the ring takes opens no cell: the copy in the ring names the
//     payload.  The ring gives each cell to one pop, and the pop opens that
//     cell one time.  The end of the channel drains the ring and opens each
//     cell that it still holds, and the payload of each open ends there.  The
//     drain takes the exclusive of each role, as the drain of
//     PermissionedChannel tells, so a live handle ends the process there.
//
// Key of a carrier
//     A copy of a cell names the payload of the cell a second time, and no
//     type reads such a copy.  So the seal and the open of a carrier take the
//     key CarrierCellKey, which only a carrier channel builds.  Only a carrier
//     channel opens a cell, and it opens only a cell that it took out of its
//     ring.
//
// Word of a Box
//     BoxWordCarrier gives the object of a Box to a word and seals the word
//     into a cell (the word of a Box of foundation/core/Ref.h).  The carrier
//     class is the authority of the words.  The end of a channel ends a
//     payload with no consume, and the end of a linear object drops it.  So
//     the Box carrier takes only a payload that is not linear
//     (DroppableBoxPayload of foundation/core/Ref.h).
//
// End of the stream
//     The end of the last producer handle ends the last producer handle of
//     the cells, so it closes the channel as fixy/concurrent/ChannelEnd.h
//     tells.  try_receive of the consumer then gives each payload that the
//     ring still holds, and NoItem::Closed after the last one.

#include <fixy/concurrent/ChannelEnd.h>
#include <fixy/concurrent/PermissionedChannel.h>
#include <fixy/concurrent/RingValue.h>
#include <fixy/concurrent/WorkingSet.h>

#include <foundation/Brand.h>
#include <foundation/ByteSeal.h>
#include <foundation/ChannelBinding.h>
#include <foundation/Linear.h>
#include <foundation/Pinned.h>
#include <foundation/Platform.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Ref.h>
#include <foundation/effects/Effect.h>
#include <foundation/permissions/Permission.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <utility>

// The claims of the carriers of this header that no lattice grades
// (foundation/diag/RowHash.h).  The spsc structs are the claims of the wire
// form, and the mpsc structs are the claims of the merge form.
namespace fixy::row_discipline {
struct spsc_box_channel;
struct spsc_box_producer;
struct spsc_box_consumer;
struct mpsc_box_channel;
struct mpsc_box_producer;
struct mpsc_box_consumer;
}  // namespace fixy::row_discipline

namespace fixy::concurrent {

namespace detail {

// The row disciplines of each form of the Box channel.
template <ChannelForm Form>
struct box_channel_disciplines;

template <>
struct box_channel_disciplines<ChannelForm::wire> {
    using channel = ::fixy::row_discipline::spsc_box_channel;
    using producer = ::fixy::row_discipline::spsc_box_producer;
    using consumer = ::fixy::row_discipline::spsc_box_consumer;
};

template <>
struct box_channel_disciplines<ChannelForm::merge> {
    using channel = ::fixy::row_discipline::mpsc_box_channel;
    using producer = ::fixy::row_discipline::mpsc_box_producer;
    using consumer = ::fixy::row_discipline::mpsc_box_consumer;
};

// The pops of a consumer handle of a carrier channel, with the shape of
// detail::consumer_pops of fixy/concurrent/PermissionedChannel.h: one
// declaration of each pop, so fixy/concurrent/HandleTraits.h reads the pole
// off the address of the member.  The handle gives the body of each pop in
// its private pop_ and receive_, and it befriends its own specialization of
// this base.
template <ChannelForm Form, typename T, typename Handle>
class carrier_consumer_pops;

template <typename T, typename Handle>
class carrier_consumer_pops<ChannelForm::wire, T, Handle> {
public:
    // The oldest payload, or no value when the ring is empty.
    [[nodiscard]] CRUCIBLE_HOT ::foundation::core::Option<T> try_pop() noexcept {
        return static_cast<Handle&>(*this).pop_();
    }

    // The oldest payload, NoItem::Empty, or NoItem::Closed after the last
    // payload of a closed channel.
    [[nodiscard]] CRUCIBLE_HOT ::foundation::core::Result<T, NoItem> try_receive() noexcept {
        return static_cast<Handle&>(*this).receive_();
    }
};

// A pop of a merge takes the tag of Nondet, as the pop of the merge form of
// PermissionedChannel does.
template <typename T, typename Handle>
class carrier_consumer_pops<ChannelForm::merge, T, Handle> {
public:
    [[nodiscard]] CRUCIBLE_HOT ::foundation::core::Option<T>
    try_pop(::foundation::effects::cap::Nondet nondet) noexcept {
        return static_cast<Handle&>(*this).pop_(nondet);
    }

    [[nodiscard]] CRUCIBLE_HOT ::foundation::core::Result<T, NoItem>
    try_receive(::foundation::effects::cap::Nondet nondet) noexcept {
        return static_cast<Handle&>(*this).receive_(nondet);
    }
};

}  // namespace detail

// The key of the seal and the open of a payload carrier (the definition
// below).
class CarrierCellKey;

// A carrier moves a payload through the cells of a ring: the payload type,
// the cell that the ring holds (a RingValue), the seal of a payload into a
// cell, the open of a cell into its payload, and the row disciplines of each
// form.  The seal and the open take the key of a carrier channel
// (CarrierCellKey), so no code outside a carrier channel opens a cell.  A
// cell that no door opens leaks its payload, so the channel opens each cell
// that it takes from the ring: a pop, a full push, and the drain at its end.
template <class Carrier>
concept PayloadCarrier =
    requires {
        typename Carrier::payload_type;
        typename Carrier::cell_type;
        typename Carrier::template row_disciplines<ChannelForm::wire>;
        typename Carrier::template row_disciplines<ChannelForm::merge>;
    } && RingValue<typename Carrier::cell_type>
    && requires(CarrierCellKey const& key, typename Carrier::payload_type&& payload,
                typename Carrier::cell_type&& cell) {
           {
               Carrier::seal(key, static_cast<typename Carrier::payload_type&&>(payload))
           } noexcept -> std::same_as<typename Carrier::cell_type>;
           {
               Carrier::open(key, static_cast<typename Carrier::cell_type&&>(cell))
           } noexcept -> std::same_as<typename Carrier::payload_type>;
       };

template <ChannelForm Form, PayloadCarrier Carrier, std::size_t Capacity, typename UserTag,
          ::foundation::brand::IsFreshBrand Brand, LaneCount... Lanes>
    requires LanesFitForm<Form, Lanes...>
class CarrierChannel;

// The key of the seal and the open of a payload carrier (key of a carrier).
// Its constructor is private, and its one friend is the class template
// CarrierChannel, so only a carrier channel seals a payload or opens a cell.
// The seal and the open take the key by reference to const, and the key does
// not copy.  Its constructor is user-provided, and its seal makes its
// assignment user-provided, so no byte route, such as std::bit_cast, builds
// a key.  A specialization of CarrierChannel is a friend too, and the rule
// specialization-home refuses each specialization outside this header.
class CarrierCellKey final {
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};

    constexpr CarrierCellKey() noexcept {}

    template <ChannelForm Form, PayloadCarrier Carrier, std::size_t Capacity, typename UserTag,
              ::foundation::brand::IsFreshBrand Brand, LaneCount... Lanes>
        requires LanesFitForm<Form, Lanes...>
    friend class CarrierChannel;

public:
    CarrierCellKey(CarrierCellKey const&) = delete("a key of a carrier lives in the frame of one seal or one open");
    CarrierCellKey& operator=(CarrierCellKey const&) = delete("a key of a carrier does not change");
    ~CarrierCellKey() = default;
};

// The carrier of the word of a Box (word of a Box).  seal gives the object of
// a Box to a word and the word to a cell.  open opens a cell and claims its
// word, so a new Box owns the object.  The class is the authority of the
// words, and only its members build the key of a word.  The object of a Box
// moves from the thread of a push to the thread of a pop, so the payload is
// Sendable (foundation/Transfer.h).  The producer can end before the pop, so
// the payload holds no borrow: it is SendableOwned.
template <::foundation::core::DroppableBoxPayload T>
    requires ::foundation::transfer::Sendable<T> && ::foundation::transfer::SendableOwned<T>
class BoxWordCarrier final {
public:
    using payload_type = ::foundation::core::Box<T>;
    using cell_type = ::foundation::core::BoxCell<T, BoxWordCarrier>;
    template <ChannelForm Form>
    using row_disciplines = detail::box_channel_disciplines<Form>;

    // Gives the object of the Box to a word and the word to a cell, for a
    // carrier channel.  The Box then holds no object.
    [[nodiscard]] static cell_type seal(CarrierCellKey const& /*key*/, payload_type&& box) noexcept {
        ::foundation::core::box_word_key<BoxWordCarrier> const word_key{};
        return std::move(box).release_to_word(word_key).seal(word_key);
    }

    // Opens a cell that a carrier channel took out of its ring, or that a full
    // ring did not copy, and claims its word.
    [[nodiscard]] static payload_type open(CarrierCellKey const& /*key*/, cell_type&& cell) noexcept {
        ::foundation::core::box_word_key<BoxWordCarrier> const word_key{};
        return ::foundation::core::claim_box(std::move(cell).open(word_key), word_key);
    }

    // A call with no key comes from outside a carrier channel.  A cell is
    // trivially copyable, so an open of a copy would end the object a second
    // time, and a sealed cell that no channel opens leaks its object.
    static void seal(payload_type&& box) = delete(
        "only a carrier channel seals a Box into a cell, because a cell that no channel opens leaks its object: "
        "move the Box through PermissionedBoxChannel");
    static void open(cell_type&& cell) = delete(
        "only a carrier channel opens a cell, because a copy of a cell opened a second time ends its object two "
        "times: take the Box from a pop of PermissionedBoxChannel");
};

// The channel of the payloads of a carrier, over the plain channel of its
// cells, in one form.  A merge names the count of its lanes after the brand,
// as the merge form of PermissionedChannel does, and Capacity is the capacity
// of each lane.
template <ChannelForm Form, PayloadCarrier Carrier, std::size_t Capacity, typename UserTag,
          ::foundation::brand::IsFreshBrand Brand, LaneCount... Lanes>
    requires LanesFitForm<Form, Lanes...>
class CarrierChannel : public ::foundation::Pinned<CarrierChannel<Form, Carrier, Capacity, UserTag, Brand, Lanes...>> {
    using cell_type = typename Carrier::cell_type;
    using cell_channel = PermissionedChannel<Form, cell_type, Capacity, UserTag, Brand, Lanes...>;
    using disciplines = typename Carrier::template row_disciplines<Form>;

public:
    using value_type = typename Carrier::payload_type;
    using user_tag = UserTag;
    using brand_type = Brand;
    using whole_tag = typename cell_channel::whole_tag;
    using producer_tag = typename cell_channel::producer_tag;
    using consumer_tag = typename cell_channel::consumer_tag;

    static constexpr ChannelForm channel_form = Form;
    static constexpr std::size_t channel_capacity = cell_channel::channel_capacity;
    static constexpr LaneCount lane_count = cell_channel::lane_count;
    using row_discipline = typename disciplines::channel;
    using row_payload = value_type;

    // A wire channel starts with no handle.  The caller keeps both tokens.
    CarrierChannel() noexcept
        requires(Form == ChannelForm::wire)
    = default;

    // The pool of the inner merge channel parks the producer token of the
    // split root, and each producer handle holds one share of it.
    explicit CarrierChannel(::foundation::permissions::Permission<producer_tag, Brand>&& producer_root) noexcept
        requires(Form == ChannelForm::merge)
        : cells_{std::move(producer_root)} {}

    // Each payload that the ring still holds ends here (cells).  The drop
    // holds no state, as the drain of a merge asks.  A destructor takes no
    // tag of Nondet, so a merge takes the lease of its producer root at rest:
    // each producer handle borrows the channel and ended before this end, and
    // a live one ends the process.  The root goes back to the pool after the
    // claim of the drain ends, because a deposit takes the claim of the
    // producer side.
    ~CarrierChannel() {
        if constexpr (Form == ChannelForm::wire) {
            typename cell_channel::DrainClaim claim = cells_.claim_drain();
            claim.drain(CellDrop{});
        } else {
            typename cell_channel::ProducerLease root = cells_.claim_producer_root_at_rest();
            {
                typename cell_channel::DrainClaim claim = root.claim_drain();
                claim.drain(CellDrop{});
            }
            std::move(root).deposit();
        }
    }

    class [[nodiscard]][[= ::foundation::linear::linear_when<Form == ChannelForm::wire>]] ProducerEnd {
        typename cell_channel::ProducerEnd cells_;

        [[nodiscard]] explicit ProducerEnd(typename cell_channel::ProducerEnd&& cells) noexcept
            : cells_{std::move(cells)} {}
        friend class CarrierChannel;

    public:
        // A push touches the lines of the channel of the cells and one cell,
        // and not the payload behind the cell.
        static constexpr std::size_t per_call_working_set = cell_channel::ProducerEnd::per_call_working_set;
        using row_discipline = typename disciplines::producer;
        using row_payload = value_type;
        using brand_type = Brand;
        // The channel of the cells.  The handles of this channel report it,
        // so a pipeline joins them as it joins the handles of the inner
        // channel.
        using channel_type = cell_channel;
        static constexpr ChannelForm channel_form = Form;
        // The capacity of the channel.  A check of the waits reads it from the
        // type of the handle, as from the type of the channel.
        static constexpr std::size_t channel_capacity = cell_channel::channel_capacity;

        ProducerEnd(ProducerEnd const&) =
            delete("ProducerEnd owns the producer token or one pool share — copy would duplicate it");
        ProducerEnd& operator=(ProducerEnd const&) =
            delete("ProducerEnd owns the producer token or one pool share — assignment would overwrite it");
        [[nodiscard]] ProducerEnd(ProducerEnd&&) noexcept = default;
        ProducerEnd& operator=(ProducerEnd&&) =
            delete("ProducerEnd binds to ONE channel for life — rebinding would orphan the original token");
        ~ProducerEnd() = default;

        // The release door of the inner handle of a wire.
        [[nodiscard]] ::foundation::permissions::Permission<producer_tag, Brand> release() && noexcept
            requires(Form == ChannelForm::wire)
        {
            return std::move(cells_).release();
        }

        // The close door of the inner handle: the producer ends its stream
        // before the end of its scope.
        void close() && noexcept { std::move(cells_).close(); }

        // Gives the payload to the ring.  The result is empty when the ring
        // took the cell, and holds the same payload when the ring was full.
        // A full ring took no copy of the cell, so the open of the cell gives
        // the one payload back.
        [[nodiscard]] CRUCIBLE_HOT ::foundation::core::Option<value_type> try_push(value_type&& payload) noexcept {
            cell_type cell = seal_(std::move(payload));
            if (cells_.try_push(cell)) [[likely]] {
                return ::foundation::core::none;
            }
            return ::foundation::core::Option<value_type>::some(open_(std::move(cell)));
        }

        // Gives the payload to the ring, with the wait of push_waiting of the
        // channel of the cells while the ring is full.  The payload is sealed
        // one time, so a wait moves no payload.
        template <WaitPolicy Policy, class Ctx>
            requires CtxFitsWaitPolicy<Ctx, Policy>
        void push_waiting(Ctx const& ctx, EventCount& room, value_type&& payload) noexcept {
            cell_type const cell = seal_(std::move(payload));
            ::fixy::concurrent::push_waiting<Policy>(ctx, cells_, room, cell);
        }

        [[nodiscard]] bool empty_approx(::foundation::effects::cap::Nondet nondet) const noexcept {
            return cells_.empty_approx(nondet);
        }
        [[nodiscard]] std::size_t size_approx(::foundation::effects::cap::Nondet nondet) const noexcept {
            return cells_.size_approx(nondet);
        }
        [[nodiscard]] static constexpr std::size_t capacity() noexcept { return channel_capacity; }

        // The lane that this producer of a merge claimed, the lane of the
        // inner handle.
        [[nodiscard]] constexpr typename cell_channel::lane_index lane() const noexcept
            requires(Form == ChannelForm::merge)
        {
            return cells_.lane();
        }

        [[nodiscard]] constexpr ::foundation::ChannelIdentity<cell_channel> channel_identity() const noexcept {
            return cells_.channel_identity();
        }
    };

    class [[nodiscard]][[= ::foundation::linear::linear{}]] ConsumerEnd
        : public detail::carrier_consumer_pops<Form, value_type, ConsumerEnd> {
        typename cell_channel::ConsumerEnd cells_;

        [[nodiscard]] explicit ConsumerEnd(typename cell_channel::ConsumerEnd&& cells) noexcept
            : cells_{std::move(cells)} {}
        friend class CarrierChannel;
        friend class detail::carrier_consumer_pops<Form, value_type, ConsumerEnd>;

        // The bodies of the pops of detail::carrier_consumer_pops.  The pack
        // holds the tag of Nondet for a merge and no value for a wire, and
        // each pop gives it to the pop of the channel of the cells.  The ring
        // gives each cell to one pop, and the pop opens it one time.
        template <typename... PopTag>
        [[nodiscard, gnu::always_inline]] ::foundation::core::Option<value_type> pop_(PopTag... tag) noexcept {
            ::foundation::core::Option<cell_type> const popped = cells_.try_pop(tag...);
            return popped.match(
                [](cell_type cell) noexcept {
                    return ::foundation::core::Option<value_type>::some(open_(std::move(cell)));
                },
                []() noexcept { return ::foundation::core::Option<value_type>{::foundation::core::none}; });
        }

        template <typename... PopTag>
        [[nodiscard, gnu::always_inline]] ::foundation::core::Result<value_type, NoItem>
        receive_(PopTag... tag) noexcept {
            ::foundation::core::Result<cell_type, NoItem> const received = cells_.try_receive(tag...);
            return received.match(
                [](cell_type cell) noexcept {
                    return ::foundation::core::Result<value_type, NoItem>{open_(std::move(cell))};
                },
                [](NoItem why) noexcept {
                    return ::foundation::core::Result<value_type, NoItem>{::foundation::core::err(why)};
                });
        }

    public:
        // A pop touches the same lines, and not the payload behind the cell.
        static constexpr std::size_t per_call_working_set = cell_channel::ConsumerEnd::per_call_working_set;
        using row_discipline = typename disciplines::consumer;
        using row_payload = value_type;
        using brand_type = Brand;
        using channel_type = cell_channel;
        static constexpr ChannelForm channel_form = Form;
        static constexpr std::size_t channel_capacity = cell_channel::channel_capacity;

        ConsumerEnd(ConsumerEnd const&) =
            delete("ConsumerEnd owns the Consumer Permission — copy would duplicate the linear token");
        ConsumerEnd& operator=(ConsumerEnd const&) =
            delete("ConsumerEnd owns the Consumer Permission — assignment would overwrite the linear token");
        [[nodiscard]] ConsumerEnd(ConsumerEnd&&) noexcept = default;
        ConsumerEnd& operator=(ConsumerEnd&&) =
            delete("ConsumerEnd binds to ONE channel for life — rebinding would orphan the original Permission");
        ~ConsumerEnd() = default;

        // The release door of the inner handle.
        [[nodiscard]] ::foundation::permissions::Permission<consumer_tag, Brand> release() && noexcept {
            return std::move(cells_).release();
        }

        [[nodiscard]] bool empty_approx(::foundation::effects::cap::Nondet nondet) const noexcept {
            return cells_.empty_approx(nondet);
        }
        [[nodiscard]] std::size_t size_approx(::foundation::effects::cap::Nondet nondet) const noexcept {
            return cells_.size_approx(nondet);
        }
        [[nodiscard]] static constexpr std::size_t capacity() noexcept { return channel_capacity; }

        // The closed state of the channel of the cells, with acquire order.
        [[nodiscard]] bool is_closed() const noexcept { return cells_.is_closed(); }

        // As the receive of a merge, and it calls freed with the index of each
        // lane whose tail the receive of the cells published (the door of the
        // merge form of PermissionedChannel).  The receive opens the cell of
        // the item one time.
        template <class Freed>
            requires(Form == ChannelForm::merge)
        [[nodiscard]] ::foundation::core::Result<value_type, NoItem>
        try_receive_freeing(::foundation::effects::cap::Nondet nondet, Freed&& freed) noexcept {
            ::foundation::core::Result<cell_type, NoItem> const received =
                cells_.try_receive_freeing(nondet, static_cast<Freed&&>(freed));
            return received.match(
                [](cell_type cell) noexcept {
                    return ::foundation::core::Result<value_type, NoItem>{open_(std::move(cell))};
                },
                [](NoItem why) noexcept {
                    return ::foundation::core::Result<value_type, NoItem>{::foundation::core::err(why)};
                });
        }

        // The oldest payload, or NoItem::Closed after the last payload of a
        // closed channel, with the wait of receive_waiting of the channel of
        // the cells.
        template <WaitPolicy Policy, class Ctx, typename... PopTag>
            requires CtxFitsWaitPolicy<Ctx, Policy>
        [[nodiscard]] ::foundation::core::Result<value_type, NoItem> receive_waiting(Ctx const& ctx, EventCount& events,
                                                                                     PopTag... tag) noexcept {
            ::foundation::core::Result<cell_type, NoItem> const received =
                cells_.template receive_waiting<Policy>(ctx, events, tag...);
            return received.match(
                [](cell_type cell) noexcept {
                    return ::foundation::core::Result<value_type, NoItem>{open_(std::move(cell))};
                },
                [](NoItem why) noexcept {
                    return ::foundation::core::Result<value_type, NoItem>{::foundation::core::err(why)};
                });
        }

        [[nodiscard]] constexpr ::foundation::ChannelIdentity<cell_channel> channel_identity() const noexcept {
            return cells_.channel_identity();
        }
    };

    // The handles that the frame doors of fixy/concurrent/
    // PermissionedChannel.h give a body on the scope brand Scope.
    template <::foundation::brand::IsBrand Scope>
    using producer_handle = ProducerHandle<CarrierChannel, Scope>;
    template <::foundation::brand::IsBrand Scope>
    using consumer_handle = ConsumerHandle<CarrierChannel, Scope>;

    // The claim doors of the ends.  Each takes the key of the frame doors and
    // gives it to the door of the inner channel, so only a frame door opens an
    // end.

    // The producer door of a wire, which the inner channel gives: it takes the
    // claim of the producer role.
    [[nodiscard]] ProducerEnd producer(ChannelFrameKey const& key,
                                       ::foundation::permissions::Permission<producer_tag, Brand>&& perm) noexcept
        requires(Form == ChannelForm::wire)
    {
        return ProducerEnd{cells_.producer(key, std::move(perm))};
    }

    // The producer door of a merge.  It lends a share of the producer pool and
    // claims a lane, as the door of the inner channel does.  It gives no value
    // for two reasons, which mean the same to a caller, no seat for one more
    // producer:
    //   - an exclusive transition holds the producer root, or
    //   - each lane is claimed, so lane_count producer handles live.
    // A lent handle opens the channel.  The lane of a producer comes from the
    // race of the claims, so the order of the payloads across lanes is Nondet,
    // and the payloads of one lane come in the order of their pushes.  The
    // lend and the claim read the schedule, so the door takes the tag of
    // Nondet, as the door of the inner channel does.
    [[nodiscard]] ::foundation::core::Option<ProducerEnd> producer(ChannelFrameKey const& key,
                                                                   ::foundation::effects::cap::Nondet nondet) noexcept
        requires(Form == ChannelForm::merge)
    {
        CRUCIBLE_TRY(lent, cells_.producer(key, nondet));
        return ::foundation::core::Option<ProducerEnd>::some(ProducerEnd{std::move(lent)});
    }

    // Takes the claim of the consumer role first, so a second live consumer
    // handle ends the process here.
    [[nodiscard]] ConsumerEnd consumer(ChannelFrameKey const& key,
                                       ::foundation::permissions::Permission<consumer_tag, Brand>&& perm) noexcept {
        return ConsumerEnd{cells_.consumer(key, std::move(perm))};
    }

    // The producer root of a merge while it is out of the pool of the inner
    // channel: the lease of the inner channel (the lease of fixy/concurrent/
    // PermissionedChannel.h), behind the one door that a carrier channel
    // gives.  While the root is out, the pool lends no share, so no payload
    // lands.  The lease gives only its deposit.  The lease of the inner
    // channel also gives the claim of a drain, whose drop gets each cell, and
    // a cell that the drop does not open leaks its payload.  So no door of
    // this lease reaches the inner lease.  Only the carrier channel builds a
    // lease, from the lease of its inner channel.  A lease is linear, as the
    // inner lease is: the deposit consumes it.  A move empties the binding of
    // the inner lease, so the deposit of an emptied lease ends the process.
    class [[nodiscard]][[= ::foundation::linear::linear{}]][[= ::foundation::linear::authority{}]]
                       [[= ::foundation::transfer::not_shareable{}]] ProducerLease final {
        typename cell_channel::ProducerLease cells_;

        [[nodiscard]] explicit ProducerLease(typename cell_channel::ProducerLease&& cells) noexcept
            : cells_{std::move(cells)} {}
        friend class CarrierChannel;

    public:
        ProducerLease(ProducerLease const&) =
            delete("a lease is the one producer root of its channel out of the pool, and a copy is a second");
        ProducerLease& operator=(ProducerLease const&) = delete("a lease names one channel for its life");
        [[nodiscard]] ProducerLease(ProducerLease&&) noexcept = default;
        ProducerLease&
        operator=(ProducerLease&&) = delete("an assignment over a live lease would end it with no deposit");
        ~ProducerLease() = default;

        // Gives the root back to the pool of the inner channel, and the pool
        // lends again.
        void deposit() && noexcept { std::move(cells_).deposit(); }
    };

    // Takes the producer root of a merge out of the pool of the inner
    // channel when no producer handle lives, or gives no value while one
    // lives.  The root comes out as the lease of this channel (ProducerLease).
    // The withdraw is a claim door of the inner channel, and it takes the tag
    // of Nondet, as that door does.  The result type is deduced, as the
    // result of that door is.
    [[nodiscard]] auto try_withdraw_producer_root(::foundation::effects::cap::Nondet nondet) noexcept
        requires(Form == ChannelForm::merge)
    {
        using Withdrawn = ::foundation::core::Option<ProducerLease>;
        CRUCIBLE_LET_ELSE(cells, cells_.try_withdraw_producer_root(nondet), Withdrawn{::foundation::core::none});
        return Withdrawn::some(ProducerLease{std::move(cells)});
    }

    [[nodiscard]] std::uint64_t outstanding_producers() const noexcept
        requires(Form == ChannelForm::merge)
    {
        return cells_.outstanding_producers();
    }
    [[nodiscard]] bool is_exclusive_active() const noexcept { return cells_.is_exclusive_active(); }
    [[nodiscard]] bool empty_approx(::foundation::effects::cap::Nondet nondet) const noexcept {
        return cells_.empty_approx(nondet);
    }
    [[nodiscard]] std::size_t size_approx(::foundation::effects::cap::Nondet nondet) const noexcept {
        return cells_.size_approx(nondet);
    }
    [[nodiscard]] static constexpr std::size_t capacity() noexcept { return Capacity; }

    // True when the last producer handle ended and no handle opened the
    // channel after it.  A snapshot for a test: a consumer reads the end
    // through try_receive.
    [[nodiscard]] bool is_closed() const noexcept { return cells_.is_closed(); }

private:
    // The two doors of the cells of the carrier, with the key that only this
    // class builds.  seal_ gives a payload to a cell.  open_ opens a cell that
    // the ring gave to one pop, or that a full ring did not copy.
    [[nodiscard]] static cell_type seal_(value_type&& payload) noexcept {
        CarrierCellKey const key{};
        return Carrier::seal(key, std::move(payload));
    }

    [[nodiscard]] static value_type open_(cell_type&& cell) noexcept {
        CarrierCellKey const key{};
        return Carrier::open(key, std::move(cell));
    }

    // The drop of the drain at the end: the payload of each cell ends.  The
    // class is empty, as the drain of a merge asks.
    struct CellDrop final {
        void operator()(cell_type cell) const noexcept { static_cast<void>(open_(std::move(cell))); }
    };

    cell_channel cells_;
};

// The Box channel: the carrier channel of the word of a Box (BoxWordCarrier).
// The constraints of the Box carrier stand here too, so the refusal of a
// payload names the Box channel.
template <ChannelForm Form, ::foundation::core::DroppableBoxPayload T, std::size_t Capacity, typename UserTag,
          ::foundation::brand::IsFreshBrand Brand, LaneCount... Lanes>
    requires ::foundation::transfer::Sendable<T> && ::foundation::transfer::SendableOwned<T>
using PermissionedBoxChannel = CarrierChannel<Form, BoxWordCarrier<T>, Capacity, UserTag, Brand, Lanes...>;

// The Box channel of a whole root of type Root, as channel_t.  A root of the
// merge form names the count of the lanes after it.
template <::foundation::core::DroppableBoxPayload T, std::size_t Capacity, typename Root, LaneCount... Lanes>
using box_channel_t = PermissionedBoxChannel<detail::channel_root_parts<Root>::form, T, Capacity,
                                             typename detail::channel_root_parts<Root>::user_tag,
                                             typename detail::channel_root_parts<Root>::brand, Lanes...>;

}  // namespace fixy::concurrent
