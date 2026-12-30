#pragma once

// The session that a channel handle runs.  end_for names the end of each role
// of a channel, and default_proto_for_t names the protocol of that role.
// mint_substrate_session takes a frame handle of the end by move and gives
// the first session handle, so the session owns the channel handle for its
// whole life.  The handle carries the scope brand of its frame, so the
// session ends inside that frame too.
//
// The table holds each form of the permissioned channel of
// fixy/concurrent/PermissionedChannel.h, and the merge channel of values of
// fixy/concurrent/MergeChannel.h with its first and its late producers.
//
// Exit of a merge channel
//   An end of a merge channel owes its close, and the close gives an EndProof.
//   So the protocol of a merge channel has an exit, and at the exit close() of
//   the session gives the end back to its caller:
//     producer   Loop<Select<Send<T, Continue>, End>>
//     consumer   its dual, whose exit comes after the close of the last producer
//   The words of the choice cost no message.  An item says that one more item
//   came, and the close of a producer says the end.  A producer that leaves
//   between its Select and its Send wrote nothing, so a consumer reads whole
//   items only.
//   A send over a merge pole gives a OneOf: the handle after the send, or the
//   producer with the item that nobody took, when the consumer closed and the
//   lane is full.
//   A branch and a send wait until an item, room or the close of the other side
//   comes.  To end such a wait earlier, call branch or send of HandleFactory of
//   fixy/session/Handle.h with a stop test.  The handle then stays at its step, and
//   detach_with_resource(reason) gives the end back for its close.
//
// Limits
//   - A merge channel of Boxes and a parked channel are not in the table.  A step
//     writes a value that it can keep, and a wait of a session notifies no count.
//   - No crash session runs over a pole (PlainSessionResource of
//     fixy/session/Admission.h), so the end of a process in the middle of a
//     protocol tells its peer nothing.
//   - No recorder takes a session over a merge pole (RecordableHandle of
//     fixy/session/Recording.h).
//   - A thread that must wait at a step holds no second session, also none of a
//     different channel, because a pole states no priority.  The watch ends the process
//     before such a wait (the order of the waits of fixy/session/Watch.h).  A step that
//     finds its item or its room does not wait, so a thread can run two sessions while
//     no step waits.  A stop test does not lift this rule, because it can stay silent.
//     No pole has a way to state a priority, because one number would not help.  A
//     thread that receives from one channel and sends into another one waits on each
//     while it holds the other, and no order of two numbers lets both waits pass.  A
//     priority would only move the refusal from the first empty input to the first full
//     output, and a test with few items never fills one.  Such a thread is a stage: it
//     takes the two ends with no session (fixy/channels/StageEndpointBridge.h).  The
//     edges of the graph of a pipeline run forward, so its waits close no cycle
//     (the marked system of fixy/concurrent/StageNet.h).
//   - try_send of an endpoint over a merge producer answers only true or false.  After
//     the close of the consumer it says false for ever and tells no reason.  A caller
//     that must learn the close takes the session or the producer out of the endpoint.
//
// fixy/session/Admission.h refuses a raw pointer to a channel handle as a
// session resource, because the handle can move or die first.  So the
// session takes the handle by move.  The gate does not ask that the
// footprint of one call fits a residency tier, because a context carries
// no residency tier (foundation/effects/Ctx.h).

#include <fixy/concurrent/ChannelEnd.h>
#include <fixy/concurrent/HandleTraits.h>
#include <fixy/concurrent/MergeChannel.h>
#include <fixy/concurrent/PermissionedChannel.h>
#include <fixy/session/Entry.h>
#include <fixy/session/Handle.h>
#include <fixy/session/LabelWord.h>
#include <fixy/session/Transport.h>

#include <foundation/Linear.h>
#include <foundation/effects/Ctx.h>
#include <foundation/reflect/Instance.h>

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <utility>

namespace fixy::channels {

enum class Direction : std::uint8_t {
    Producer = 0,
    Consumer = 1,
};

namespace detail {

// The channels of the table.  The set is read by reflection off the two
// templates, so no other type joins it, and a cv-qualified channel is not a
// channel of the table.
template <class Substr>
concept IsBridgedChannel = std::same_as<Substr, std::remove_cvref_t<Substr>>
                        && (::foundation::reflect::IsInstanceOf<Substr, ^^::fixy::concurrent::PermissionedChannel>
                            || (::foundation::reflect::IsInstanceOf<Substr, ^^::fixy::concurrent::MergeChannel>
                                && ::fixy::concurrent::ChannelValue<typename Substr::value_type>));

// The ends of the channel owe a close, so its protocol has an exit.
template <class Substr>
concept EndsOweAClose = ::foundation::linear::owes_consume_at_end(^^typename Substr::ConsumerEnd);

// The protocol of the producer.  A specialization picks it, so the build makes one protocol only.
template <class Substr>
struct producer_proto {
    using type = ::fixy::session::Loop<::fixy::session::Send<typename Substr::value_type, ::fixy::session::Continue>>;
};
template <class Substr>
    requires EndsOweAClose<Substr>
struct producer_proto<Substr> {
    using type = ::fixy::session::Loop<::fixy::session::Select<
        ::fixy::session::Send<typename Substr::value_type, ::fixy::session::Continue>, ::fixy::session::End>>;
};

}  // namespace detail

// Each form names its ends ProducerEnd and ConsumerEnd, so one rule gives the
// end of each role of each form.  A session and an endpoint run over a frame
// handle of the end (the frame doors of fixy/concurrent/
// PermissionedChannel.h), and each gate reads the end, whose pole shape and
// protocol are those of each of its handles.
template <class Substr, Direction Dir>
struct end_for;

template <class Substr, Direction Dir>
    requires detail::IsBridgedChannel<Substr>
struct end_for<Substr, Dir> {
    using type =
        std::conditional_t<Dir == Direction::Producer, typename Substr::ProducerEnd, typename Substr::ConsumerEnd>;
};

template <class Substr, Direction Dir>
using end_for_t = typename end_for<Substr, Dir>::type;

// A pole of the direction of the channel: its end, or a frame handle of it.
template <class Pole, class Substr, Direction Dir>
concept PoleOfDirection = (Dir == Direction::Producer && ::fixy::concurrent::ProducerPoleOf<Pole, Substr>)
                       || (Dir == Direction::Consumer && ::fixy::concurrent::ConsumerPoleOf<Pole, Substr>);

// The rest of this comment is about a channel whose ends owe no close.
//
// A loop with no exit branch is the deliberate spelling of a stream that
// runs until it is torn down.  Shutdown is a detach carrying a typed
// reason, detach_reason::InfiniteLoopProtocol, not a branch the protocol
// offers.  The detach releases the channel handle that the session owns.
//
// The protocol of a channel is one value for the channel: the producer end
// sends each value, and the consumer end runs the dual of the producer end.
// So the two ends of one channel run dual protocols, although each mint
// gives one end.  The protocols are aliases, and no unit can specialize an
// alias, so no unit can give one end a protocol of its own.

template <class Substr>
    requires detail::IsBridgedChannel<Substr>
using producer_proto_t = typename detail::producer_proto<Substr>::type;

template <class Substr, Direction Dir>
    requires detail::IsBridgedChannel<Substr>
using default_proto_for_t = std::conditional_t<Dir == Direction::Producer, producer_proto_t<Substr>,
                                               ::fixy::session::dual_of_t<producer_proto_t<Substr>>>;

namespace detail {

template <class Substr, Direction Dir>
concept HasEndFor = requires { typename end_for<Substr, Dir>::type; };

template <class Substr, Direction Dir>
concept HasDefaultProtoFor = requires { typename default_proto_for_t<Substr, Dir>; };

// The end of a direction has the pole shape of that direction, so a stage
// can take a handle of it.  fixy/concurrent/StageShape.h reads the same
// shape.
template <class Substr, Direction Dir>
concept EndHasPoleOf = (Dir == Direction::Producer && ::fixy::concurrent::is_producer_handle_v<end_for_t<Substr, Dir>>)
                    || (Dir == Direction::Consumer && ::fixy::concurrent::is_consumer_handle_v<end_for_t<Substr, Dir>>);

}  // namespace detail

// A direction is bridgeable when the table names both its end and its
// protocol, and the end has the pole shape of the direction.  Only the
// channels of the table have a row, so the concept is closed over them.
template <class Substr, Direction Dir>
concept IsBridgeableDirection =
    detail::HasEndFor<Substr, Dir> && detail::HasDefaultProtoFor<Substr, Dir> && detail::EndHasPoleOf<Substr, Dir>;

// The pole table of the bridge (fixy/session/Admission.h, section The pole
// table of a channel): an end of a bridged channel, and each frame handle of
// the end, runs the protocol of its direction, and each pole of the other
// direction runs the protocol of that direction.  The producer writes with
// try_push and the consumer reads with try_pop.  The pop of a merge takes
// the bare tag of Nondet from the context of the step, so that context holds
// Nondet.
template <class Pole>
    requires detail::IsBridgedChannel<typename Pole::channel_type>
          && (::fixy::concurrent::ProducerPoleOf<Pole, typename Pole::channel_type>
              || ::fixy::concurrent::ConsumerPoleOf<Pole, typename Pole::channel_type>)
struct bridged_pole_protocols {
    using value_type = typename Pole::channel_type::value_type;
    static constexpr Direction direction = ::fixy::concurrent::ProducerPoleOf<Pole, typename Pole::channel_type>
                                             ? Direction::Producer
                                             : Direction::Consumer;
    static constexpr Direction other_direction =
        direction == Direction::Producer ? Direction::Consumer : Direction::Producer;
    using self_protocol = default_proto_for_t<typename Pole::channel_type, direction>;
    using peer_protocol = default_proto_for_t<typename Pole::channel_type, other_direction>;
    // The channels of fixy/concurrent live in the memory of one process.
    static constexpr ::fixy::session::SessionReach session_reach = ::fixy::session::SessionReach::Local;

    template <::foundation::effects::IsCtx Ctx>
        requires(direction == Direction::Producer)
    [[nodiscard]] static constexpr bool write(Ctx const& /*ctx*/, Pole& pole, value_type& value) noexcept {
        return pole.try_push(value);
    }

    // The write of a merge pole that learns that the consumer closed.  The push copies the value
    // into its cell, so the value stays as it was after each other answer.
    template <::foundation::effects::IsCtx Ctx>
        requires(direction == Direction::Producer) && detail::EndsOweAClose<typename Pole::channel_type>
    [[nodiscard]] static ::fixy::session::PoleWrite write_or_gone(Ctx const& /*ctx*/, Pole& pole,
                                                                  value_type& value) noexcept {
        using ::fixy::session::PoleWrite;
        return pole.try_send(value).match([](::fixy::concurrent::ItemTaken) noexcept { return PoleWrite::taken; },
                                          [](::fixy::concurrent::LaneFull) noexcept { return PoleWrite::full; },
                                          [](::fixy::concurrent::ConsumerGone) noexcept { return PoleWrite::gone; });
    }

    // The words of the exit (the exit of a merge channel).  The item or the close tells the
    // choice, so the producer writes no word.
    template <class Next, ::foundation::effects::IsCtx Ctx>
        requires(direction == Direction::Producer) && detail::EndsOweAClose<typename Pole::channel_type>
    [[nodiscard]] static constexpr bool write_word(Ctx const& /*ctx*/, Pole& /*pole*/,
                                                   ::fixy::session::LabelWord /*word*/) noexcept {
        return true;
    }
    template <::foundation::effects::IsCtx Ctx>
        requires(direction == Direction::Consumer) && detail::EndsOweAClose<typename Pole::channel_type>
             && ::foundation::effects::CtxOwnsCapability<Ctx, ::foundation::effects::Effect::Nondet>
    [[nodiscard]] static ::fixy::Option<::fixy::session::LabelWord> read_word(Ctx const& ctx, Pole& pole) noexcept {
        using ::fixy::session::LabelWord;
        using Choice = typename self_protocol::body;
        return pole.look(::foundation::effects::extract_bare_from_ctx<::foundation::effects::Effect::Nondet>(ctx))
            .match(
                [](::fixy::concurrent::ItemWaits) noexcept {
                    return ::fixy::some(LabelWord{::fixy::session::detail::branch_wire_word_of<Choice, 0>()});
                },
                [](::fixy::concurrent::RingEmpty) noexcept { return ::fixy::Option<LabelWord>{}; },
                [](::fixy::concurrent::StreamEnded) noexcept {
                    return ::fixy::some(LabelWord{::fixy::session::detail::branch_wire_word_of<Choice, 1>()});
                });
    }

    template <std::same_as<value_type> T, ::foundation::effects::IsCtx Ctx>
        requires(direction == Direction::Consumer)
             && (!::fixy::concurrent::is_merge_consumer_handle_v<Pole>
                 || ::foundation::effects::CtxOwnsCapability<Ctx, ::foundation::effects::Effect::Nondet>)
    [[nodiscard]] static constexpr ::fixy::Option<T> read([[maybe_unused]] Ctx const& ctx, Pole& pole) noexcept {
        if constexpr (::fixy::concurrent::is_merge_consumer_handle_v<Pole>) {
            return pole.try_pop(
                ::foundation::effects::extract_bare_from_ctx<::foundation::effects::Effect::Nondet>(ctx));
        } else {
            return pole.try_pop();
        }
    }
};

// The gate of mint_substrate_session: a bridgeable direction, and the gate
// of the pole door of fixy/session/Handle.h for its end.  So the context
// admits each effect that a payload of the protocol carries.  The pop of a
// merge pole takes the bare tag of Nondet, so the context of such a pole
// holds Nondet.
template <class Substr, Direction Dir, class Ctx>
concept CtxFitsSubstrateSessionMint =
    ::foundation::effects::IsCtx<Ctx> && IsBridgeableDirection<Substr, Dir>
    && ::fixy::session::CtxFitsPoleSession<Ctx, end_for_t<Substr, Dir>>
    && (!::fixy::concurrent::is_merge_consumer_handle_v<end_for_t<Substr, Dir>>
        || ::foundation::effects::CtxOwnsCapability<Ctx, ::foundation::effects::Effect::Nondet>);

// The value that a session or an endpoint of the direction takes: a frame handle of the end of a
// channel of frames, or an end of a merge channel, which its scope mint gives with no frame.
template <class Handle, class Substr, Direction Dir>
concept FrameHandleOfDirection =
    (Dir == Direction::Producer && ::fixy::concurrent::FrameProducerHandleOf<Handle, Substr>)
    || (Dir == Direction::Consumer && ::fixy::concurrent::FrameConsumerHandleOf<Handle, Substr>)
    || (detail::EndsOweAClose<Substr> && PoleOfDirection<Handle, Substr, Dir>);

// The gate of mint_substrate_session for one handle: the gate of the
// direction, and a frame handle of its end that comes in by move.
template <class Substr, Direction Dir, class Ctx, class Handle>
concept CtxFitsSubstrateSessionHandle =
    CtxFitsSubstrateSessionMint<Substr, Dir, Ctx> && FrameHandleOfDirection<Handle, Substr, Dir>;

// The handle comes in by move.  The caller keeps only a moved-from handle,
// which reaches no channel, so the session and the caller never act on the
// channel at the same time.  The pole door takes the protocol of the handle
// from the table above.
template <class Substr, Direction Dir, ::foundation::effects::IsCtx Ctx, class Handle>
    requires CtxFitsSubstrateSessionHandle<Substr, Dir, Ctx, Handle>
[[nodiscard]] constexpr auto mint_substrate_session(Ctx const& ctx, Handle&& handle) noexcept {
    return ::fixy::session::SessionMintDoor::open_pole<::fixy::session::DefaultAbandonmentPolicy>(ctx,
                                                                                                  std::move(handle));
}

}  // namespace fixy::channels

// The family of the bridge in the root of the pole tables.  The
// registration stands in the file of its template.
namespace fixy::session::pole_tables::bridge {

inline constexpr ::fixy::session::pole_table permissioned_channel{.table = ^^::fixy::channels::bridged_pole_protocols};

inline constexpr ::fixy::session::transition::seal table_seal{.kind = ^^::fixy::session::pole_table, .count = 1};

}  // namespace fixy::session::pole_tables::bridge
