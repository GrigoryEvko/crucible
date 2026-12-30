#pragma once

// A channel whose memory comes from the protocol that runs over it.
//
//   mint_forked_channel<Proto, SelfTag, PeerTag>(ctx, parent, self_body, peer_body)
//
// The mint makes the channel, starts the two sides on two threads and joins them, as the
// mint of the same name in fixy/session/Mint.h does with two Resources of the caller.  Here
// the caller gives no Resource and no transport.  Each body steps with its context:
//
//   auto waits = std::move(head).send(ctx, question);
//   auto [answer, next] = std::move(waits).recv(ctx);
//   auto at_end = std::move(next).template select<1>(ctx);
//
// Lines of the channel
//   The type of the protocol decides (fixy/session/Turns.h), and no caller chooses:
//   - A dialog, where the sides speak in turn with one message each, runs over a wire of
//     turns (fixy/concurrent/TurnWire.h).  A message then arrives after one trip of a line.
//   - Each other protocol gets one ring for each direction that has messages
//     (fixy/concurrent/SpscRing.h).  When the protocol bounds the messages under way, the
//     ring holds that many, so no send waits for room.  A direction with no bound gets a ring
//     of at most kStreamBytes and kMostStreamItems.
//
// Messages
//   The messages of one direction have one type (sent_message_t of
//   fixy/session/ChannelMessage.h).  A word of a choice or of a label travels with the value
//   after it, so a branch with a value costs one message (fixy/session/Turns.h).  Each
//   message is a value of a ring (RingValue of fixy/concurrent/RingValue.h), so a protocol
//   that moves a permission, a protocol or a linear value gets no channel here.  Its mint
//   takes two Resources.
//
// Known work
//   A body can state the work that a message costs it: a static function work_of(value)
//   that gives a count of multiplies (foundation/core/WorkChain.h).  The other side then
//   looks for the answer at a better time.  A wrong count costs time and no more.
//
// Waits
//   A side that finds no message, or no room, spins for 50 microseconds, or for 10 in a
//   process with a CPU limit, or for the default spin that the program set (doze_spin_of
//   of foundation/os/WaitBudget.h).  Then it naps on a word of its own (NapWord of
//   foundation/os/WakeWord.h).  A side whose last messages came later than that naps at
//   once, until they come early again (Doze of foundation/os/WaitEngine.h).  Only a side whose
//   context owns Effect::Div naps, and each other one spins until its peer moves (the polls
//   of wait_scope of fixy/session/Watch.h).  So the thread of the program never sleeps
//   here, and a fork whose sides can wait long names Div in its context.  A side cannot
//   post the open envelopes of its heap before a nap, because its context can own no Alloc
//   (foundation/alloc/Outbox.h).
//
//   A side has one word for a message.  A side that sends a stream has a second one for room.
//   The other side notifies the first word after each send, and the second one after each
//   receive.  So a receive makes no call of the kernel for a side that waits for an answer.
//   A notify costs one load of a line that stays shared while nobody naps, and one call of
//   the kernel for a side that naps.  So a side that waits long burns no core, and its
//   message still wakes it at once.
//
// Memory
//   The channel lives in a frame of the mint, which joins both sides before it returns.
//   A dialog with small messages takes 4480 bytes there, and two streams take a little more
//   than two times kStreamBytes.
//   What a side alone reads and writes lives in the frame of the thread of that side (Home):
//   its positions, a word that waits for its value, and the value that came with a word.  The
//   pole that a handle owns is one reference to that home.  So a step of the session moves
//   one word, and no thread shares a line for its own state.  Two positions of a protocol can
//   have one type, and only one of them follows a word.  So the home keeps at run time that a
//   word or a value waits.
//
// Safety
//   A side has one home, because only the fork of the session mints has the key that builds
//   one.  The home gives the one pole of its side, and no body reaches the home.
//   The handle proves each turn at compile time: two sends in a row, a receive in place of a
//   send, and an end with a message under way have no step in the protocol, so they do not
//   compile.  The body of a side gets its own end and never the other one.  A receive gives
//   the value and no borrow of the lines, so a later send cannot change it.

#include <fixy/concurrent/RingValue.h>
#include <fixy/concurrent/SpscRing.h>
#include <fixy/concurrent/TurnWire.h>
#include <fixy/session/Admission.h>
#include <fixy/session/ChannelMessage.h>
#include <fixy/session/Handle.h>
#include <fixy/session/Mint.h>
#include <fixy/session/Protocol.h>
#include <fixy/session/Turns.h>

#include <foundation/Linear.h>
#include <foundation/NoObject.h>
#include <foundation/Pinned.h>
#include <foundation/Transfer.h>
#include <foundation/core/Bits.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Compare.h>
#include <foundation/core/Ref.h>
#include <foundation/core/WorkChain.h>
#include <foundation/os/WakeWord.h>
#include <foundation/permissions/Permission.h>

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <meta>
#include <type_traits>
#include <utility>

namespace fixy::session {

// The most bytes and the most items of the ring of a direction with no bound.
inline constexpr std::size_t kStreamBytes = 16384;
inline constexpr std::size_t kMostStreamItems = 1024;

// The two sides of a channel: the side that runs the protocol of the mint, and its peer.
struct ChannelSelf final {};
struct ChannelPeer final {};

// The body states the work that a value of type T costs it (the known work).
template <typename Body, typename T>
concept StatesWork = requires(T const& value) {
    { Body::work_of(value) } noexcept -> std::same_as<::foundation::core::WorkSteps>;
};

// A protocol whose messages a ring or a wire can carry: plain messages of ring values.
template <typename Proto>
concept ChannelCarriesProtocol =
    WellFormedRunnableProtocol<Proto> && message_bounds_v<Proto>.is_plain
    && (std::is_void_v<sent_message_t<Proto>> || ::fixy::concurrent::RingValue<sent_message_t<Proto>>)
    && (std::is_void_v<received_message_t<Proto>> || ::fixy::concurrent::RingValue<received_message_t<Proto>>);

namespace detail {

// The owner of the proofs of the lines of a channel (foundation/SoleWriterProof.h).  Only the
// lines call it, and they call it for the side that the home of a channel names.
template <typename Lines>
class LinesOwner final : ::foundation::NoObject<LinesOwner<Lines>> {
    friend Lines;

    template <typename Proof>
    [[nodiscard, gnu::always_inline]] static Proof prove() noexcept {
        return Proof{};
    }
};

// The lines of a dialog: one wire, and the side that sends first asks.
template <typename SelfItem, typename PeerItem, bool SelfAsks>
class TurnChannelLines final {
    using Question = std::conditional_t<SelfAsks, SelfItem, PeerItem>;
    using Answer = std::conditional_t<SelfAsks, PeerItem, SelfItem>;
    using Owner = LinesOwner<TurnChannelLines>;
    using Wire = ::fixy::concurrent::TurnWire<Question, Answer, Owner>;

    Wire wire_{::fixy::concurrent::single_wire};

    template <typename Side>
    static constexpr bool asks_ = std::same_as<Side, ChannelSelf> == SelfAsks;

public:
    template <typename Side>
    using Position = std::conditional_t<asks_<Side>, typename Wire::AskerPosition, typename Wire::AnswererPosition>;

    template <typename Side>
    [[nodiscard]] Position<Side> open() const noexcept {
        if constexpr (asks_<Side>) {
            return wire_.open_asker(Owner::template prove<typename Wire::asker_proof>());
        } else {
            return wire_.open_answerer(Owner::template prove<typename Wire::answerer_proof>());
        }
    }
    // The peer has read each earlier message of this side, so a send never waits.
    template <typename Side, typename Item>
    [[nodiscard, gnu::always_inline]] bool try_send(Position<Side>& own, Item const& item) noexcept {
        if constexpr (asks_<Side>) {
            wire_.ask_proven(Owner::template prove<typename Wire::asker_proof>(), own, item);
        } else {
            wire_.answer_proven(Owner::template prove<typename Wire::answerer_proof>(), own, item);
        }
        return true;
    }
    template <typename Side>
    [[nodiscard, gnu::always_inline]] auto try_hear(Position<Side>& own,
                                                    ::foundation::core::WorkSteps known) const noexcept {
        if constexpr (asks_<Side>) {
            return wire_.try_hear_answer_proven(Owner::template prove<typename Wire::asker_proof>(), own, known);
        } else {
            return wire_.try_hear_question_proven(Owner::template prove<typename Wire::answerer_proof>(), own, known);
        }
    }
};

// The place of a ring of a direction with no message.
struct NoRing final {};

// The capacity of the ring of a direction with this bound.  A direction with no message has
// none.
template <typename Item>
[[nodiscard]] consteval std::size_t ring_capacity_of(MessageBound bound) noexcept {
    if constexpr (std::is_void_v<Item>) {
        return 0;
    } else {
        using ::foundation::core::max;
        std::size_t const stream = ::foundation::core::bit_floor(kStreamBytes / sizeof(Item));
        return bound.count().match(
            [](std::size_t count) noexcept {
                return ::foundation::core::bit_ceil(max(count, std::size_t{2}))
                    .expect("a protocol has fewer messages under way than half of all numbers");
            },
            [stream]() noexcept { return max(::foundation::core::min(stream, kMostStreamItems), std::size_t{2}); });
    }
}

template <typename Item, std::size_t Capacity, typename Owner>
struct RingOf final {
    using type = ::fixy::concurrent::SpscRing<Item, Capacity, Owner>;
};
template <std::size_t Capacity, typename Owner>
struct RingOf<void, Capacity, Owner> final {
    using type = NoRing;
};

// The lines of each other protocol: one ring for each direction with messages.
template <typename SelfItem, typename PeerItem, std::size_t SelfCapacity, std::size_t PeerCapacity>
class RingChannelLines final {
    using Owner = LinesOwner<RingChannelLines>;
    using SelfRing = typename RingOf<SelfItem, SelfCapacity, Owner>::type;
    using PeerRing = typename RingOf<PeerItem, PeerCapacity, Owner>::type;

    [[no_unique_address]] SelfRing from_self_{};
    [[no_unique_address]] PeerRing from_peer_{};

    [[nodiscard]] static auto open_producer_(NoRing const&) noexcept { return NoRing{}; }
    template <typename Ring>
    [[nodiscard]] static auto open_producer_(Ring const& ring) noexcept {
        return ring.open_producer(Owner::template prove<typename Ring::producer_proof>());
    }
    [[nodiscard]] static auto open_consumer_(NoRing const&) noexcept { return NoRing{}; }
    template <typename Ring>
    [[nodiscard]] static auto open_consumer_(Ring const& ring) noexcept {
        return ring.open_consumer(Owner::template prove<typename Ring::consumer_proof>());
    }

    template <typename Side>
    [[nodiscard]] auto& out_() noexcept {
        if constexpr (std::same_as<Side, ChannelSelf>) {
            return from_self_;
        } else {
            return from_peer_;
        }
    }
    template <typename Side>
    [[nodiscard]] auto& in_() noexcept {
        if constexpr (std::same_as<Side, ChannelSelf>) {
            return from_peer_;
        } else {
            return from_self_;
        }
    }

    template <typename Out, typename In>
    struct Ends final {
        [[no_unique_address]] Out out;
        [[no_unique_address]] In in;
    };

public:
    template <typename Side>
    using Position = Ends<decltype(open_producer_(std::declval<RingChannelLines&>().template out_<Side>())),
                          decltype(open_consumer_(std::declval<RingChannelLines&>().template in_<Side>()))>;

    template <typename Side>
    [[nodiscard]] Position<Side> open() noexcept {
        return {.out = open_producer_(out_<Side>()), .in = open_consumer_(in_<Side>())};
    }
    template <typename Side, typename Item>
    [[nodiscard, gnu::always_inline]] bool try_send(Position<Side>& own, Item const& item) noexcept {
        auto& ring = out_<Side>();
        using Ring = std::remove_reference_t<decltype(ring)>;
        return ring.try_push_proven(Owner::template prove<typename Ring::producer_proof>(), own.out, item);
    }
    template <typename Side>
    [[nodiscard, gnu::always_inline]] auto try_hear(Position<Side>& own,
                                                    ::foundation::core::WorkSteps /*known*/) noexcept {
        auto& ring = in_<Side>();
        using Ring = std::remove_reference_t<decltype(ring)>;
        return ring.try_pop_proven(Owner::template prove<typename Ring::consumer_proof>(), own.in);
    }
};

// The lines that the protocol gets (the lines of the channel).
template <typename Proto>
struct ChannelLinesOf final {
    using type = RingChannelLines<sent_message_t<Proto>, received_message_t<Proto>,
                                  ring_capacity_of<sent_message_t<Proto>>(message_bounds_v<Proto>.sent),
                                  ring_capacity_of<received_message_t<Proto>>(message_bounds_v<Proto>.received)>;
};
template <is_dialog_v Proto>
struct ChannelLinesOf<Proto> final {
    using type = TurnChannelLines<sent_message_t<Proto>, received_message_t<Proto>, sends_first_v<Proto>>;
};

// A message that holds a word or one of some values.
[[nodiscard]] consteval bool is_channel_message(std::meta::info type) {
    return std::meta::has_template_arguments(type) && std::meta::template_of(type) == ^^ChannelMessage;
}

// The value that came beside a word and waits for its step, in a direction that sends such
// messages.  When the values of the direction have one type, the value itself waits here, and
// else its message.  The next step then reads one word of memory for a value of one word.
template <typename Item>
class HeldValue final {};
template <typename Item>
    requires(is_channel_message(^^Item))
class HeldValue<Item> final {
    static constexpr bool holds_message_ = std::is_void_v<typename Item::sole_value_type>;
    using Held = std::conditional_t<holds_message_, Item, typename Item::sole_value_type>;

    ::foundation::core::Option<Held> held_ = ::foundation::core::none;

public:
    [[gnu::always_inline]] void keep_value_of(Item const& message) noexcept {
        if (!message.has_value()) return;
        if constexpr (holds_message_) {
            held_ = ::foundation::core::some(message);
        } else {
            held_ = ::foundation::core::some(message.template value<Held>());
        }
    }
    [[nodiscard, gnu::always_inline]] bool is_waiting() const noexcept { return held_.is_some(); }
    template <typename T>
    [[nodiscard, gnu::always_inline]] ::foundation::core::Option<T> take() noexcept {
        if constexpr (holds_message_) {
            return held_.take().match(
                [](Item const message) noexcept { return ::foundation::core::some(message.template value<T>()); },
                []() noexcept { return ::foundation::core::Option<T>{}; });
        } else {
            static_assert(std::same_as<Held, T>, "a step takes a value of the type that the direction sends");
            return held_.take();
        }
    }
};

}  // namespace detail

template <typename Channel, typename Side>
class ProtocolPole;

namespace detail {

[[nodiscard]] consteval bool is_protocol_pole(std::meta::info type) {
    return std::meta::has_template_arguments(type) && std::meta::template_of(type) == ^^ProtocolPole;
}

}  // namespace detail

template <typename Pole>
    requires(detail::is_protocol_pole(^^Pole))
struct protocol_pole_protocols;

// The brand of each borrow of a channel, and of each borrow of a home.  The channel lives in
// a frame of its mint, and a home in the frame of its thread, so each outlives its borrows.
struct ProtocolChannelBrand final {};
struct ChannelHomeBrand final {};

namespace detail {

// The place of the word for room of a side that always finds room.
template <typename Side>
struct NeverWaitsForRoom final {};

}  // namespace detail

// The channel of a protocol between two bodies.  SelfBody and PeerBody are the reflections of
// the classes of the bodies, because the channel holds no body.  A side reads from them the
// work that the other body states.  Two threads reach the channel at one time: its lines are
// private, only the home of each side reads and writes them, and the turn words and the
// counts of the lines order each cell.  So the channel states synchronized{}
// (foundation/Transfer.h).
template <ChannelCarriesProtocol Proto, std::meta::info SelfBody, std::meta::info PeerBody>
class[[= ::foundation::transfer::synchronized{}]] ProtocolChannel final
    : public ::foundation::Pinned<ProtocolChannel<Proto, SelfBody, PeerBody>> {
    using Lines = typename detail::ChannelLinesOf<Proto>::type;

public:
    // True when a side can wait for room: its direction has messages and no bound of the ones
    // under way (the lines of the channel).
    template <typename Side>
    static constexpr bool waits_for_room =
        std::same_as<Side, ChannelSelf>
            ? !std::is_void_v<sent_message_t<Proto>> && message_bounds_v<Proto>.sent.count().is_none()
            : !std::is_void_v<received_message_t<Proto>> && message_bounds_v<Proto>.received.count().is_none();

private:
    template <typename Side>
    using RoomWord =
        std::conditional_t<waits_for_room<Side>, ::foundation::os::NapWord, detail::NeverWaitsForRoom<Side>>;

    Lines lines_{};
    // The words on which the thread of each side naps while it waits for a message or for room
    // (waits).  Each one has a cache line of its own, which the other side only reads while
    // nobody naps.
    alignas(64)::foundation::os::NapWord self_waits_{};
    alignas(64)::foundation::os::NapWord peer_waits_{};
    alignas(64) [[no_unique_address]] RoomWord<ChannelSelf> self_room_{};
    alignas(64) [[no_unique_address]] RoomWord<ChannelPeer> peer_room_{};

    // The word of a side for a message.
    template <typename Side>
    [[nodiscard]] ::foundation::os::NapWord const& message_word_of_() const noexcept {
        if constexpr (std::same_as<Side, ChannelSelf>) {
            return self_waits_;
        } else {
            return peer_waits_;
        }
    }
    // The word of a side for room.
    template <typename Side>
        requires waits_for_room<Side>
    [[nodiscard]] ::foundation::os::NapWord const& room_word_of_() const noexcept {
        if constexpr (std::same_as<Side, ChannelSelf>) {
            return self_room_;
        } else {
            return peer_room_;
        }
    }

public:
    template <typename Side>
    class Home;

    using brand_type = ProtocolChannelBrand;
    using protocol = Proto;
    // The home of each side, which the fork builds in the frame of the thread of the side.
    using self_home = Home<ChannelSelf>;
    using peer_home = Home<ChannelPeer>;
    // The protocol of a side, and the body of the other side.
    template <typename Side>
    using protocol_of = std::conditional_t<std::same_as<Side, ChannelSelf>, Proto, dual_of_t<Proto>>;
    template <typename Side>
    using other_body = typename[:std::same_as<Side, ChannelSelf> ? PeerBody : SelfBody:];

    ProtocolChannel() noexcept = default;
};

// The pole of a side: the Resource that the session of the side owns.  It is one reference to
// the home of the side.  Only the home builds it, and only the pole table reads it.
template <typename Channel, typename Side>
class [[nodiscard]] ProtocolPole final {
    using Home = typename Channel::template Home<Side>;

    ::foundation::core::Ref<Home, ChannelHomeBrand> home_;
    [[no_unique_address]] MoveOnlyResource move_only_{};

    explicit ProtocolPole(Home& home) noexcept : home_{::foundation::core::to(home)} {}
    friend Home;
    friend struct protocol_pole_protocols<ProtocolPole>;

public:
    using channel_type = Channel;
    using self_protocol = typename Channel::template protocol_of<Side>;
    static constexpr bool waits_for_room = Channel::template waits_for_room<Side>;
};

// What one side alone reads and writes.  It lives in the frame of the thread of the side,
// and the pole of the side refers to it.  Its constructor takes the key of the session mints
// (SessionOpenKey of fixy/session/Handle.h), and the fork calls it one time for each side.  So
// a home proves that its thread is the one thread of the side, as the claim of a drain does
// (the proof of a door of foundation/Transfer.h).  The check of synchronized{} reads this
// class through a probe type for Side, which stands for the peer.
template <ChannelCarriesProtocol Proto, std::meta::info SelfBody, std::meta::info PeerBody>
template <typename Side>
class[[= ::foundation::transfer::thread_bound{}]]
     [[= ::foundation::transfer::not_shareable{}]] ProtocolChannel<Proto, SelfBody, PeerBody>::Home final
    : public ::foundation::Pinned<Home<Side>> {
    using Sends = sent_message_t<protocol_of<Side>>;
    using Hears = received_message_t<protocol_of<Side>>;
    using OtherBody = other_body<Side>;

    ::foundation::core::Ref<ProtocolChannel, ProtocolChannelBrand> channel_;
    typename Lines::template Position<Side> own_;
    // A word that waits for the value of the next step.
    ::foundation::core::Option<LabelWord> word_ = ::foundation::core::none;
    // The work that the other body states for the last message of this side.
    ::foundation::core::WorkSteps known_ = ::foundation::core::kNoWork;
    // The value whose word a step took, until the next step takes it.
    [[no_unique_address]] detail::HeldValue<Hears> held_{};

    using OtherSide = std::conditional_t<std::same_as<Side, ChannelSelf>, ChannelPeer, ChannelSelf>;

    // Each step that can end a wait of the other side notifies the word of that wait (waits).
    template <typename Item>
    [[nodiscard, gnu::always_inline]] bool try_send_(Item const& item) noexcept {
        if (!channel_->lines_.template try_send<Side>(own_, item)) return false;
        channel_->template message_word_of_<OtherSide>().notify();
        return true;
    }
    [[nodiscard, gnu::always_inline]] auto try_hear_() noexcept {
        auto heard = channel_->lines_.template try_hear<Side>(own_, known_);
        if constexpr (waits_for_room<OtherSide>) {
            if (heard.is_some()) channel_->template room_word_of_<OtherSide>().notify();
        }
        return heard;
    }
    // The message of a value, with the word that waits for it.
    template <typename T>
    [[nodiscard, gnu::always_inline]] Sends message_of_(T const& value) const noexcept {
        return word_.match([&value](LabelWord word) noexcept { return Sends::of_both(word, value); },
                           [&value]() noexcept -> Sends {
                               if constexpr (Sends::template sends_alone<T>()) {
                                   return Sends::of_value(value);
                               } else {
                                   ::foundation::core::fatal("each value of this type follows a word");
                               }
                           });
    }

public:
    using brand_type = ChannelHomeBrand;
    using pole_type = ProtocolPole<ProtocolChannel, Side>;

    Home(SessionOpenKey const& /*key*/, ProtocolChannel& channel) noexcept
        : channel_{::foundation::core::to(channel)}, own_{channel.lines_.template open<Side>()} {}

    [[nodiscard]] pole_type pole() noexcept { return pole_type{*this}; }

    // The words on which this side naps while it waits for a message, and for room.
    [[nodiscard]] WaitWordRef wait_word() const noexcept {
        return ::foundation::core::to(channel_->template message_word_of_<Side>());
    }
    [[nodiscard]] WaitWordRef room_word() const noexcept
        requires waits_for_room<Side>
    {
        return ::foundation::core::to(channel_->template room_word_of_<Side>());
    }

    // Sends a value, with the word that waits for it.  A ring with no room takes neither.
    template <typename T>
    [[nodiscard, gnu::always_inline]] bool try_send_value(T const& value) noexcept {
        if constexpr (std::same_as<Sends, T>) {
            if (!try_send_(value)) return false;
        } else {
            if (!try_send_(message_of_(value))) return false;
            word_ = ::foundation::core::none;
        }
        if constexpr (StatesWork<OtherBody, T>) {
            known_ = OtherBody::work_of(value);
        } else {
            known_ = ::foundation::core::kNoWork;
        }
        return true;
    }

    // Sends a word, or keeps it for the value of the position after it.
    template <typename Next>
    [[nodiscard, gnu::always_inline]] bool try_send_word(LabelWord word) noexcept {
        known_ = ::foundation::core::kNoWork;
        if constexpr (is_plain_send_v<Next>) {
            word_ = ::foundation::core::some(word);
            return true;
        } else if constexpr (std::same_as<Sends, LabelWord>) {
            return try_send_(word);
        } else {
            return try_send_(Sends::of_word(word));
        }
    }

    // The next value, or no value when none came.
    template <typename T>
    [[nodiscard, gnu::always_inline]] ::foundation::core::Option<T> try_hear_value() noexcept {
        if constexpr (std::same_as<Hears, T>) {
            return try_hear_();
        } else {
            if (held_.is_waiting()) return held_.template take<T>();
            return try_hear_().match(
                [](Hears const message) noexcept { return ::foundation::core::some(message.template value<T>()); },
                []() noexcept { return ::foundation::core::Option<T>{}; });
        }
    }

    // The next word, or no value when none came.  A value beside it stays here for its step.
    [[nodiscard, gnu::always_inline]] ::foundation::core::Option<LabelWord> try_hear_word() noexcept {
        if constexpr (std::same_as<Hears, LabelWord>) {
            return try_hear_();
        } else {
            return try_hear_().match(
                [this](Hears const message) noexcept {
                    held_.keep_value_of(message);
                    return ::foundation::core::some(message.word());
                },
                []() noexcept { return ::foundation::core::Option<LabelWord>{}; });
        }
    }
};

// The pole table of the channel (fixy/session/Admission.h).
template <typename Pole>
    requires(detail::is_protocol_pole(^^Pole))
struct protocol_pole_protocols {
    using self_protocol = typename Pole::self_protocol;
    using peer_protocol = dual_of_t<self_protocol>;
    // The channel lives in the memory of one process.
    static constexpr SessionReach session_reach = SessionReach::Local;

    [[nodiscard]] static WaitWordRef wait_word(Pole const& pole) noexcept { return pole.home_->wait_word(); }
    [[nodiscard]] static WaitWordRef room_word(Pole const& pole) noexcept
        requires(Pole::waits_for_room)
    {
        return pole.home_->room_word();
    }

    template <typename T, ::foundation::effects::IsCtx Ctx>
    [[nodiscard, gnu::always_inline]] static bool write(Ctx const& /*ctx*/, Pole& pole, T& value) noexcept {
        return pole.home_->try_send_value(value);
    }
    template <typename Next, ::foundation::effects::IsCtx Ctx>
    [[nodiscard, gnu::always_inline]] static bool write_word(Ctx const& /*ctx*/, Pole& pole, LabelWord word) noexcept {
        return pole.home_->template try_send_word<Next>(word);
    }
    template <typename T, ::foundation::effects::IsCtx Ctx>
    [[nodiscard, gnu::always_inline]] static ::foundation::core::Option<T> read(Ctx const& /*ctx*/,
                                                                                Pole& pole) noexcept {
        return pole.home_->template try_hear_value<T>();
    }
    template <::foundation::effects::IsCtx Ctx>
    [[nodiscard, gnu::always_inline]] static ::foundation::core::Option<LabelWord> read_word(Ctx const& /*ctx*/,
                                                                                             Pole& pole) noexcept {
        return pole.home_->try_hear_word();
    }
};

namespace pole_tables::protocol_channel {

inline constexpr pole_table protocol_channel{.table = ^^protocol_pole_protocols};

inline constexpr transition::seal table_seal{.kind = ^^pole_table, .count = 1};

}  // namespace pole_tables::protocol_channel

// The gate of the mint below: a protocol that the channel carries, and the gate of the fork
// of the two poles of the channel (CtxFitsForkedPoles of fixy/session/Handle.h).
template <typename Ctx, typename Proto, typename Parent, typename Brand, typename SelfTag, typename PeerTag,
          typename Policy, typename SelfBody, typename PeerBody>
concept CtxFitsForkedProtocol = ChannelCarriesProtocol<Proto>
                             && CtxFitsForkedPoles<Ctx, ProtocolChannel<Proto, ^^SelfBody, ^^PeerBody>, Parent, Brand,
                                                   SelfTag, PeerTag, Policy, SelfBody, PeerBody>;

// Makes the channel of the protocol and starts its two sides on two threads.  The parent
// permission splits into SelfTag and PeerTag, the self body runs Proto, and the peer body
// runs its dual.  Each body gets its endpoint, the view of its child permission and the
// context of its thread, and it returns its endpoint at End.  The call returns the parent
// after the two threads join, or the refusal of a start that ran no side.
template <typename Proto, typename SelfTag, typename PeerTag, AbandonmentPolicy Policy = DefaultAbandonmentPolicy,
          typename Ctx, typename Parent, typename Brand, typename SelfBody, typename PeerBody>
    requires CtxFitsForkedProtocol<Ctx, Proto, Parent, Brand, SelfTag, PeerTag, Policy, SelfBody, PeerBody>
[[nodiscard]] ForkedChannelResult<Parent, Brand>
mint_forked_channel(Ctx const& ctx, ::foundation::permissions::Permission<Parent, Brand>&& parent, SelfBody self_body,
                    PeerBody peer_body, MintSite site = {}) noexcept {
    ::foundation::linear::lend_kept(self_body);
    ::foundation::linear::lend_kept(peer_body);
    return SessionMintDoor::fork_poles<ProtocolChannel<Proto, ^^SelfBody, ^^PeerBody>, SelfTag, PeerTag, Policy>(
        ctx, std::move(parent), std::move(self_body), std::move(peer_body), site);
}

}  // namespace fixy::session
