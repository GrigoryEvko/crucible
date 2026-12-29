#pragma once

// Recording: one decorator that writes each step of a session to a
// SessionEventLog (fixy/session/EventLog.h).
//
// Recorded<Inner> wraps a plain handle, a crash-watched handle
// (fixy/session/CrashTransport.h) or a checkpoint handle
// (fixy/session/Checkpoint.h).  Each operation forwards to the inner
// handle, records what happened, and wraps the successor.
//
// ── Order of the decorators ─────────────────────────────────────────
//
// Recording is the outer decorator.  The crash transport decides
// whether a message reaches the wire, so only a recorder outside it can
// see the decision: it records a send or a select to a crashed peer as
// LostToCrashedPeer, and it records the crash branch as a Stop.  The
// other order has no constructor: mint_crash_session and
// mint_checkpoint_session build their handle from a Resource, and
// nothing wraps an existing handle in either of them.
//
// ── What is recorded ────────────────────────────────────────────────
//
//   send      Send, with the fate the transport met, the digest of the
//             payload and the image of the payload in the image list of the
//             log, when the payload has an image (the digest and the image of
//             a payload, below).  A payload of a delegated session is
//             recorded as Delegate instead, with the hash of the delegated
//             protocol and of its permission set.
//   recv      Recv, with the digest and the image as for a send, or Accept
//             for a delegated session.  The crash record of a crash branch
//             is recorded as Stop, with the cause the detector saw.
//   select    Select, with the fate.  A Commit, Roll or Abort label is
//             also recorded as its checkpoint kind, Active.
//   branch    Offer, with the branch taken.  A Commit, Roll or Abort
//             label is also recorded as its checkpoint kind, Passive.
//
// A Select and an Offer record the index of the branch in the local
// protocol, and in a keyed choice the label word of the branch too.  The
// word is the one on the wire, so the recorder reads it from the
// protocol of the plain handle at the bottom of the decorators.
// replayed_branch checks one recorded event against a choice, and it
// refuses an event of a keyed choice that carries no label word.
//   close     Close.
//   detach    Detach, with the reason kind of the tag.
//   crash     Stop, LocalAbort, with the cause.
//
// The kind of a hand-off comes from the payload type in one place,
// event_for_send and event_for_recv below, so a delegation cannot be
// recorded as a plain send.  No payload is an epoched delegation, so no
// factory of fixy/session/EventLog.h writes an epoched hand-off.  An
// epoched delegation payload must join those two functions, or the
// recorder writes it as a plain Send and loses its two thresholds.

#include <fixy/session/Checkpoint.h>
#include <fixy/session/Classification.h>
#include <fixy/session/CrashTransport.h>
#include <fixy/session/EventLog.h>
#include <fixy/session/Handle.h>
#include <fixy/session/ShapeNumbers.h>

#include <foundation/Linear.h>
#include <foundation/NoObject.h>
#include <foundation/core/Array.h>
#include <foundation/core/Protocol.h>
#include <foundation/core/Record.h>
#include <foundation/core/Scalar.h>
#include <foundation/reflect/Hash.h>

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <utility>

// The row-hash identity of a recorded handle, declared and never defined.
// foundation/diag/RowHash.h folds it with the inner handle, so a recorded
// handle and the handle that it wraps take two cache slots.
namespace fixy::row_discipline {
struct recorded;
}  // namespace fixy::row_discipline

namespace fixy::session {

// ── Hashes of types ─────────────────────────────────────────────────
//
// An event names a payload, a protocol or a permission set by the id of its
// type with each brand erased (brand_erased of fixy/session/Classification.h).
// A fresh brand is a closure type, whose name depends on its unit, so no brand
// enters a stored hash.
//
// A recorder hashes in one of two ways, and its type names the way:
//   hashes_by_name    the stable id of the spelling of the type, for a log
//                     that stays in its process
//   hashes_by_number  the numbered id of the type (persisted_type_id of
//                     fixy/session/ShapeNumbers.h), for a log that the Cipher
//                     stores.  A rename of a payload, a label or a shape keeps
//                     the hash.
// Only a persisted log reaches the Cipher, and only a recorder that hashes by
// number writes a persisted log, so no hash of a name reaches the disk.
struct hashes_by_name {};
struct hashes_by_number {};

template <typename Hashing>
concept RecorderHashing = std::is_same_v<Hashing, hashes_by_name> || std::is_same_v<Hashing, hashes_by_number>;

template <typename Inner, RecorderHashing Hashing = hashes_by_name>
class Recorded;

// The hash of a payload by name, and by number.
template <typename T>
inline constexpr SchemaHash default_schema_hash{detail::brand_erased_type_id(^^T)};
template <typename T>
inline constexpr SchemaHash numbered_schema_hash{persisted_type_id(^^T)};

// The hash of a protocol reads its binders by position (binders_by_position_t
// of fixy/session/Protocol.h), so a rename of a binder changes no hash in a
// log.
template <typename T>
inline constexpr StateHash default_proto_hash{detail::brand_erased_type_id(^^binders_by_position_t<T>)};
template <typename T>
inline constexpr StateHash numbered_proto_hash{persisted_type_id(^^binders_by_position_t<T>)};

namespace detail::recording {

// The id of a type under the hashing of a recorder.  Only the way of the
// hashing is evaluated, so a recorder by name asks no number.
template <RecorderHashing Hashing, typename T>
[[nodiscard]] consteval std::uint64_t type_hash_of() {
    if constexpr (std::is_same_v<Hashing, hashes_by_name>) {
        return brand_erased_type_id(^^T);
    } else {
        return persisted_type_id(^^T);
    }
}

// The hashes of a recorder of the hashing.
template <RecorderHashing Hashing, typename T>
inline constexpr SchemaHash schema_hash_v{type_hash_of<Hashing, T>()};
template <RecorderHashing Hashing, typename T>
inline constexpr StateHash proto_hash_v{type_hash_of<Hashing, binders_by_position_t<T>>()};
template <RecorderHashing Hashing, typename T>
inline constexpr InnerPermSetHash perm_set_hash_v{type_hash_of<Hashing, T>()};

}  // namespace detail::recording

namespace detail::recording {

template <typename H>
struct is_crash_watched_shape : std::false_type {};
template <typename H, typename Self, typename Peer, typename Reliable, typename Ctx, typename Position>
struct is_crash_watched_shape<CrashWatched<H, Self, Peer, Reliable, Ctx, Position>> : std::true_type {};

template <typename H>
struct is_checkpoint_shape : std::false_type {};
template <typename Inner, typename Head, typename Loop, typename Frame>
struct is_checkpoint_shape<CheckpointHandle<Inner, Head, Loop, Frame>> : std::true_type {};

// The protocol of the plain handle under the decorators, whose wire words
// the transport carries.  A handle of an unknown shape has no entry, so
// the build stops instead of reading a word against the wrong choice.
template <typename H>
struct wire_protocol;
template <typename Proto, typename Resource, typename LoopCtx, AbandonmentPolicy Policy, typename PS>
struct wire_protocol<SessionHandle<Proto, Resource, LoopCtx, Policy, PS>> {
    using type = Proto;
};
template <typename H, typename Self, typename Peer, typename Reliable, typename Ctx, typename Position>
struct wire_protocol<CrashWatched<H, Self, Peer, Reliable, Ctx, Position>> : wire_protocol<H> {};
template <typename Inner, typename Head, typename Loop, typename Frame>
struct wire_protocol<CheckpointHandle<Inner, Head, Loop, Frame>> : wire_protocol<Inner> {};

template <typename H>
using wire_protocol_t = typename wire_protocol<H>::type;

// The event lane of a branch index holds one byte.
inline constexpr std::size_t recordable_branch_limit = 256;

// The label word that an event records for branch I of Choice: the word
// of a keyed choice, and zero otherwise.
template <typename Choice, std::size_t I>
[[nodiscard]] consteval LabelWord label_word_for_select() noexcept {
    if constexpr (is_keyed_choice_v<Choice>) {
        return ::fixy::session::detail::branch_wire_word_of<Choice, I>();
    } else {
        return LabelWord{};
    }
}

template <typename R>
struct is_crash_send_shape : std::false_type {};
template <typename Next, typename T>
struct is_crash_send_shape<CrashSend<Next, T>> : std::true_type {
    // The type of the payload that a send gives back when it did not go.
    using payload = T;
};

// The payload families a recorder knows.  A payload whose rule has the
// role hand_off is a hand-off (fixy/session/Registry.h).  Every other
// payload that Classification.h accepts is a message.
[[nodiscard]] consteval bool is_hand_off_payload(std::meta::info type) {
    const payload_lookup rule = payload_rule_of(type);
    return rule.is_found && rule.entry.role == payload_role::hand_off;
}

template <typename T>
struct is_delegation_shape : std::bool_constant<is_hand_off_payload(^^T)> {};

// The protocol and the permission set of the endpoint of a hand-off, as
// its rule names them.
template <typename T>
using hand_off_protocol_t = [:hand_off_protocol_of(^^T):];
template <typename T>
using hand_off_set_t = [:rule_argument_of(^^T, payload_rule_of(^^T).entry.set_argument):];

template <RecorderHashing Hashing, typename T>
[[nodiscard]] constexpr SessionEvent event_for_send(RoleTagId self, RoleTagId peer, DeliveryFate fate,
                                                    PayloadHash payload = no_payload_hash) noexcept {
    if constexpr (is_delegation_shape<T>::value) {
        return SessionEvent::delegate_handoff(self, peer, proto_hash_v<Hashing, hand_off_protocol_t<T>>,
                                              perm_set_hash_v<Hashing, hand_off_set_t<T>>);
    } else {
        return SessionEvent::send(self, peer, schema_hash_v<Hashing, T>, payload, fate);
    }
}

template <RecorderHashing Hashing, typename T>
[[nodiscard]] constexpr SessionEvent event_for_recv(RoleTagId self, RoleTagId peer,
                                                    PayloadHash payload = no_payload_hash) noexcept {
    if constexpr (is_delegation_shape<T>::value) {
        return SessionEvent::accept_handoff(self, peer, proto_hash_v<Hashing, hand_off_protocol_t<T>>,
                                            perm_set_hash_v<Hashing, hand_off_set_t<T>>);
    } else {
        return SessionEvent::recv(self, peer, schema_hash_v<Hashing, T>, payload);
    }
}

// ── The digest and the image of a payload ───────────────────────────
//
// A payload with a byte image (foundation/core/Protocol.h) records the hash of
// its image as its digest, and its image in the image list of the log, so a
// replay can check a send and give the value of a receive.  A leaf of the
// image, an integer, an enumeration, a float or a bool, has the bytes of its
// value as its image, in the little-endian order of the platform.  An
// Encodable class has the image of encode.  Each other payload, such as a
// handle, a permission or a Box, records no digest and no image.

template <typename T>
concept HasLeafImage = ::foundation::core::Hashable<T> && !std::is_class_v<T> && !std::is_array_v<T>;

template <typename T>
concept HasPayloadImage = HasLeafImage<T> || ::foundation::core::Encodable<T>;

// The count of bytes of the image of a payload with an image.
template <HasPayloadImage T>
inline constexpr std::size_t payload_image_bytes = [] {
    if constexpr (HasLeafImage<T>) {
        return sizeof(T);
    } else {
        return ::foundation::core::encoded_size_v<T>;
    }
}();

// The image of a payload with an image.
template <HasPayloadImage T>
[[nodiscard]] constexpr ::foundation::core::FixedArray<std::byte, payload_image_bytes<T>>
payload_image(T const& value) noexcept {
    if constexpr (HasLeafImage<T>) {
        return ::foundation::core::bit_cast<::foundation::core::FixedArray<std::byte, sizeof(T)>>(value);
    } else {
        return ::foundation::core::build_fixed_array<std::byte, payload_image_bytes<T>>(
            [&value](auto out) noexcept { ::foundation::core::encode(value, static_cast<decltype(out)&&>(out)); });
    }
}

// The digest of a message: the hash of its image, or no_payload_hash for a
// message with no image.  A value of another type than the message is read
// as the message that the send converts it to.
template <typename Message, typename T>
[[nodiscard]] constexpr PayloadHash payload_digest(T const& value) noexcept {
    if constexpr (::foundation::core::Hashable<Message>) {
        Message const& message = value;
        return PayloadHash{::foundation::core::hash(message).raw()};
    } else {
        static_cast<void>(value);
        return no_payload_hash;
    }
}

// True when the recorder writes the image of a message: a message with an
// image that is no hand-off.
template <typename T>
inline constexpr bool records_payload_image = HasPayloadImage<T> && !is_delegation_shape<T>::value;

// The recorded image of a message, or the Unit when the recorder writes none.
// A value of another type is read as for the digest.
template <typename Message, typename T>
[[nodiscard]] constexpr auto recorded_image(T const& value) noexcept {
    if constexpr (records_payload_image<Message>) {
        Message const& message = value;
        return payload_image(message);
    } else {
        static_cast<void>(value);
        return ::foundation::core::Unit{};
    }
}

template <typename Reason>
[[nodiscard]] constexpr DetachReasonKind detach_kind() noexcept {
    if constexpr (std::is_same_v<Reason, detach_reason::InfiniteLoopProtocol>)
        return DetachReasonKind::InfiniteLoopProtocol;
    else if constexpr (std::is_same_v<Reason, detach_reason::TransportClosedOutOfBand>)
        return DetachReasonKind::TransportClosedOutOfBand;
    else if constexpr (std::is_same_v<Reason, detach_reason::TestInstrumentation>)
        return DetachReasonKind::TestInstrumentation;
    else if constexpr (std::is_same_v<Reason, detach_reason::AsyncCancellation>)
        return DetachReasonKind::AsyncCancellation;
    else if constexpr (std::is_same_v<Reason, detach_reason::OwnerLifetimeBoundEarlyExit>)
        return DetachReasonKind::OwnerLifetimeBoundEarlyExit;
    else
        return DetachReasonKind::Unknown;
}

// The checkpoint kind of a branch, or no event.  The branch is read under
// its vendor pins and its names, as the checkpoint door reads it.
template <RecorderHashing Hashing, typename Branch>
[[nodiscard]] constexpr ::foundation::core::Option<SessionEvent> checkpoint_event(RoleTagId self, RoleTagId peer,
                                                                                  CheckpointRole role) noexcept {
    using Bare = ::fixy::session::detail::checkpoint::bare_t<Branch>;
    if constexpr (std::is_same_v<Bare, Roll>) {
        return ::foundation::core::some(SessionEvent::checkpoint_roll(self, peer, role));
    } else if constexpr (std::is_same_v<Bare, Abort>) {
        return ::foundation::core::some(SessionEvent::checkpoint_abort(self, peer, role));
    } else if constexpr (is_checkpoint_primitive<Bare>::value) {
        return ::foundation::core::some(
            SessionEvent::checkpoint_commit(self, peer, role, proto_hash_v<Hashing, typename Bare::next>));
    } else {
        return ::foundation::core::none;
    }
}

// The operations of the inner handle that the recorder forwards with no
// transport.  Each such member of Recorded exists only when the inner
// handle has it.  A member that takes a transport exists when the
// transport has a shape of fixy/session/Transport.h, and a shape that the
// inner handle refuses reaches the refusal of the inner handle.
template <typename Inner>
concept inner_can_detect_crash = requires(Inner&& inner) { std::move(inner).recv(); };

template <typename Inner>
concept inner_can_close = requires(Inner&& inner) { std::move(inner).close(); };

// What the close of the inner handle gives: its Resource alone, or, for an End
// handle that holds a token, the Record of the Resource and the token of each
// tag (closed_of of fixy/session/Handle.h).  A decorator states no set and
// closes to its Resource.
template <typename Inner>
struct close_of {
    using type = typename Inner::resource_type;
};

template <typename Inner>
    requires requires { typename Inner::perm_set; }
struct close_of<Inner> {
    using type =
        typename ::fixy::session::detail::closed_of<typename Inner::resource_type, typename Inner::perm_set>::type;
};

template <typename Inner>
concept inner_can_crash = requires(Inner&& inner, CrashCause cause) { std::move(inner).crash(cause); };

}  // namespace detail::recording

// What a recorder accepts: a plain handle, a crash-watched handle or a
// checkpoint handle.  The recorder reads the label words of each from the
// plain handle at the bottom of the decorators, and a handle of another
// shape has no such protocol.  A recorded handle is not one of the three,
// so the recorder does not record one session two times.
//
// The recorder has no form of a choice whose words a pole table moves, and none of a send that
// tells that the receiver left.  A session over an end of a merge channel has both
// (fixy/channels/SubstrateSessionBridge.h).  So the recorder refuses a pole that owes a consume.
template <typename H>
concept RecordableHandle = requires {
    typename H::protocol;
    typename H::resource_type;
    typename detail::recording::wire_protocol<H>::type;
} && (!ChannelPole<typename H::resource_type> || EndsWithNoConsumer<typename H::resource_type>);

// ── The persisted log ────────────────────────────────────────────────
//
// A log that the Cipher stores.  Only a recorder that hashes by number
// writes it, and the mint of such a recorder asks that each payload, label
// and shape of its protocol declares a stable number (NumberedProtocol of
// fixy/session/ShapeNumbers.h).  So each hash of a persisted log reads numbers
// and no name, and a rename of a type moves no stored byte and no file name.
// The Cipher takes only this log, so no hash of a name reaches the disk.

class PersistedSessionEventWriter;

class [[nodiscard]] PersistedSessionEventLog : ::foundation::Pinned<PersistedSessionEventLog> {
    SessionEventLog log_;

    friend PersistedSessionEventWriter mint_persisted_session_event_writer(::foundation::core::Alloc allocation,
                                                                           PersistedSessionEventLog& log) noexcept;

public:
    using event_type = SessionEvent;
    using events_type = SessionEventLog::events_type;
    using images_type = SessionEventLog::images_type;

    explicit PersistedSessionEventLog(SessionTagId id) noexcept : log_{id} {}

    [[nodiscard]] SessionTagId session() const noexcept { return log_.session(); }
    [[nodiscard]] std::size_t size() const noexcept { return log_.size(); }
    [[nodiscard]] bool empty() const noexcept { return log_.empty(); }

    [[nodiscard]] events_type events() const& noexcept { return log_.events(); }
    void events() const&& = delete(CRUCIBLE_LOG_TEMPORARY_REFUSAL);
    [[nodiscard]] images_type images() const& noexcept { return log_.images(); }
    void images() const&& = delete(CRUCIBLE_LOG_TEMPORARY_REFUSAL);
};

// The one writer of a persisted log.  It records nothing by itself: only the
// mint of a recorder that hashes by number takes it, so each event of the log
// comes from such a recorder.
class [[nodiscard]] PersistedSessionEventWriter {
    SessionEventWriter writer_;

    explicit PersistedSessionEventWriter(SessionEventWriter writer) noexcept : writer_{std::move(writer)} {}

    friend class RecordingDoor;
    friend PersistedSessionEventWriter mint_persisted_session_event_writer(::foundation::core::Alloc allocation,
                                                                           PersistedSessionEventLog& log) noexcept;

public:
    PersistedSessionEventWriter(PersistedSessionEventWriter&&) noexcept = default;
    PersistedSessionEventWriter& operator=(PersistedSessionEventWriter&&) noexcept = default;
    PersistedSessionEventWriter(const PersistedSessionEventWriter&) =
        delete("a session event log has one writer, and a copy is a second");
    PersistedSessionEventWriter& operator=(const PersistedSessionEventWriter&) =
        delete("a session event log has one writer, and a copy is a second");
    ~PersistedSessionEventWriter() = default;
};

// Mints the one writer of a persisted log, as mint_session_event_writer of
// fixy/session/EventLog.h does for a log in the memory of the process.
[[nodiscard]] inline PersistedSessionEventWriter
mint_persisted_session_event_writer(::foundation::core::Alloc allocation, PersistedSessionEventLog& log) noexcept {
    return PersistedSessionEventWriter{mint_session_event_writer(allocation, log.log_)};
}

void mint_persisted_session_event_writer(::foundation::core::Alloc, const PersistedSessionEventLog&) noexcept = delete(
    "[Event_Log_Writer_From_Const_Log] a const log is a view of the record, and a view gives no right to "
    "append.  Mint the writer from the log that this endpoint owns.");

void mint_persisted_session_event_writer(::foundation::core::Alloc, PersistedSessionEventLog&&) noexcept = delete(
    "[Event_Log_Writer_From_Temporary_Log] the log is a temporary.  The writer keeps its address, so the log "
    "must outlive each handle that records into it.");

// ── The door of the recorder ────────────────────────────────────────
//
// The one class that builds a recorder and steps it.  The recorder
// befriends this class and no other, and no class template, so no
// specialization of the recorder reaches the constructor or the inner
// handle of another.  The class is final, and it is defined in this
// header, so a second definition in a translation unit that includes the
// header is a redefinition error.
//
// Each public member either states the whole gate of
// mint_recorded_session (make), or takes a live recorder and does one
// complete step on it: it steps the inner handle, records what happened,
// and wraps the successor.  The recorder forwards each step here, so a
// direct call is the same operation as the method.  No object of the
// class exists.
class RecordingDoor final : ::foundation::NoObject<RecordingDoor> {
    // Moves the writer of the log from the recorder of a step to the
    // recorder of its successor, so each step records before it wraps.
    template <typename Inner, typename Hashing, typename Next>
    [[nodiscard]] static constexpr Recorded<Next, Hashing> wrap_(Recorded<Inner, Hashing>& from, Next next) noexcept {
        return Recorded<Next, Hashing>{std::move(next), std::move(from.writer_), from.self_, from.peer_};
    }

    template <typename Inner, typename Hashing>
    static void record_(Recorded<Inner, Hashing>& recorder, SessionEvent event) {
        recorder.record_(event);
    }

    // Records the event of a send or a receive, with the image of its message
    // when the recorder writes one (the digest and the image of a payload).
    template <typename Inner, typename Hashing, std::size_t Bytes>
    static void record_message_(Recorded<Inner, Hashing>& recorder, SessionEvent event,
                                ::foundation::core::FixedArray<std::byte, Bytes> const& image) {
        recorder.writer_.record_now(event, image.view());
    }
    template <typename Inner, typename Hashing>
    static void record_message_(Recorded<Inner, Hashing>& recorder, SessionEvent event,
                                ::foundation::core::Unit /*none*/) {
        recorder.record_(event);
    }

    // Records the receive of a value, and gives the value and the recorder
    // of the successor in one Record.  The transport form and the pole form
    // of a receive both end here.  A structured binding gives the two out.
    template <typename Inner, typename Hashing, typename Value, typename Next>
    [[nodiscard]] static constexpr auto received_(Recorded<Inner, Hashing>& recorder, Value value, Next next) {
        using Message = typename Inner::protocol::message_type;
        if constexpr (std::is_same_v<Value, Message>) {
            record_message_(recorder,
                            detail::recording::event_for_recv<Hashing, Message>(
                                recorder.self_, recorder.peer_, detail::recording::payload_digest<Message>(value)),
                            detail::recording::recorded_image<Message>(value));
        } else {
            record_(recorder, detail::recording::event_for_recv<Hashing, Message>(recorder.self_, recorder.peer_));
        }
        return ::foundation::core::Record{std::move(value), wrap_(recorder, std::move(next))};
    }

    // Records the select of branch I with its fate, and the checkpoint of the
    // branch when it opens one, and gives the recorder of the successor.  The
    // transport form and the form of a pole of a select both end here.
    template <std::size_t I, typename Inner, typename Hashing, typename Next>
    [[nodiscard]] static constexpr auto selected_(Recorded<Inner, Hashing>& recorder, Next next, DeliveryFate fate) {
        using Wire = detail::recording::wire_protocol_t<Inner>;
        record_(recorder, SessionEvent::select(recorder.self_, recorder.peer_, BranchIndex{std::uint8_t{I}}, fate,
                                               detail::recording::label_word_for_select<Wire, I>()));
        using Branch = branch_at_t<typename Inner::protocol, I>;
        for (SessionEvent const& event : detail::recording::checkpoint_event<Hashing, Branch>(
                 recorder.self_, recorder.peer_, CheckpointRole::Active))
            record_(recorder, event);
        return wrap_(recorder, std::move(next));
    }

    // The parts of a recorder that the step of a branch moves to the closure
    // of its handler: the one writer of the log, and the two roles.
    struct seat {
        SessionEventWriter writer;
        RoleTagId self;
        RoleTagId peer;
    };

    // Records the passive checkpoint of branch I, when the peer took that
    // branch and it opens one.
    template <typename Hashing, typename Branch, std::size_t I>
    static void record_passive_branch_(seat& held, std::size_t taken) {
        if (taken != I) return;
        for (SessionEvent const& event :
             detail::recording::checkpoint_event<Hashing, Branch>(held.self, held.peer, CheckpointRole::Passive))
            held.writer.record_now(event);
    }

    template <typename Hashing, typename Choice, std::size_t... Is>
    static void record_passive_checkpoint_(seat& held, std::size_t taken, std::index_sequence<Is...>) {
        (record_passive_branch_<Hashing, branch_at_t<Choice, Is>, Is>(held, taken), ...);
    }

public:
    // mint_recorded_session: puts the recorder around the handle.  The
    // recorder writes each step of the handle to the log of the writer, with
    // self and peer as the two roles.
    template <typename H>
        requires RecordableHandle<H>
    [[nodiscard]] static constexpr Recorded<H> make(H handle, SessionEventWriter writer, RoleTagId self,
                                                    RoleTagId peer) noexcept {
        return Recorded<H>{std::move(handle), std::move(writer), self, peer};
    }

    // The recorder of a persisted log: it hashes by number, so the protocol
    // reduces to numbers (NumberedProtocol of fixy/session/ShapeNumbers.h).
    template <typename H, typename Writer>
        requires std::same_as<Writer, PersistedSessionEventWriter> && RecordableHandle<H>
              && NumberedProtocol<typename H::protocol>
    [[nodiscard]] static constexpr Recorded<H, hashes_by_number> make(H handle, Writer writer, RoleTagId self,
                                                                      RoleTagId peer) noexcept {
        return Recorded<H, hashes_by_number>{std::move(handle), std::move(writer.writer_), self, peer};
    }

    // The recorder hands the inner handle a write of the same shape as the
    // transport, which notes when the transport took the payload.  A payload
    // that no transport took, because the peer had crashed, is recorded as
    // lost to the crashed peer.
    //
    // The value goes by reference to the send of the inner handle, which
    // takes it by value.  So the recorder moves a payload one time, as a
    // plain send does.  It keeps no moved-from copy of the payload.
    template <typename Inner, typename Hashing, typename T, typename Transport>
        requires is_send_v<typename Inner::protocol> && (!is_keyed_step_v<typename Inner::protocol>)
              && (!ChannelPole<typename Inner::resource_type>)
              && WriteTransport<Transport, typename Inner::resource_type, typename Inner::protocol::message_type>
    [[nodiscard]] static constexpr auto send(Recorded<Inner, Hashing>&& recorder, T&& value, Transport transport) {
        ::foundation::linear::lend_kept(transport);
        using Message = typename Inner::protocol::message_type;
        // The send moves the value, so the digest and the image come first.
        PayloadHash const digest = detail::recording::payload_digest<Message>(value);
        auto const image = detail::recording::recorded_image<Message>(value);
        bool is_delivered = false;
        auto marked = detail::observed_write<Message, typename Inner::resource_type>(
            std::move(transport), [&is_delivered]() noexcept { is_delivered = true; });
        auto result = std::move(recorder.inner_).send(std::forward<T>(value), std::move(marked));
        record_message_(recorder,
                        detail::recording::event_for_send<Hashing, Message>(
                            recorder.self_, recorder.peer_,
                            is_delivered ? DeliveryFate::Delivered : DeliveryFate::LostToCrashedPeer, digest),
                        image);
        if constexpr (detail::recording::is_crash_send_shape<decltype(result)>::value) {
            using Wrapped = decltype(wrap_(recorder, std::move(result.next)));
            return CrashSend<Wrapped, Message>{wrap_(recorder, std::move(result.next)), std::move(result.undelivered)};
        } else {
            return wrap_(recorder, std::move(result));
        }
    }

    template <typename Inner, typename Hashing, typename Transport>
        requires is_recv_v<typename Inner::protocol> && (!is_keyed_step_v<typename Inner::protocol>)
              && (!ChannelPole<typename Inner::resource_type>)
              && ReadTransport<Transport, typename Inner::resource_type, typename Inner::protocol::message_type>
    [[nodiscard]] static constexpr auto recv(Recorded<Inner, Hashing>&& recorder, Transport transport) {
        ::foundation::linear::lend_kept(transport);
        auto [value, next] = std::move(recorder.inner_).recv(std::move(transport));
        return received_(recorder, std::move(value), std::move(next));
    }

    // A recorded session over a pole of a channel steps through the pole form
    // of the inner handle, which uses the transport of the pole table.  No
    // mint wraps a pole in a crash watch (fixy/channels/EndpointMint.h), so a
    // send of a pole returns only when the write of its table took the
    // payload, and the event records the payload as delivered.
    template <typename Inner, typename Hashing, typename Ctx, typename T>
        requires is_send_v<typename Inner::protocol> && (!is_keyed_step_v<typename Inner::protocol>)
              && PoleWritesIn<typename Inner::resource_type, Ctx, typename Inner::protocol::message_type>
    [[nodiscard]] static constexpr auto send(Recorded<Inner, Hashing>&& recorder, Ctx const& ctx, T&& value) {
        using Message = typename Inner::protocol::message_type;
        PayloadHash const digest = detail::recording::payload_digest<Message>(value);
        auto const image = detail::recording::recorded_image<Message>(value);
        auto next = std::move(recorder.inner_).send(ctx, std::forward<T>(value));
        record_message_(recorder,
                        detail::recording::event_for_send<Hashing, Message>(recorder.self_, recorder.peer_,
                                                                            DeliveryFate::Delivered, digest),
                        image);
        return wrap_(recorder, std::move(next));
    }

    template <typename Inner, typename Hashing, typename Ctx>
        requires is_recv_v<typename Inner::protocol> && (!is_keyed_step_v<typename Inner::protocol>)
              && PoleReadsIn<typename Inner::resource_type, Ctx, typename Inner::protocol::message_type>
    [[nodiscard]] static constexpr auto recv(Recorded<Inner, Hashing>&& recorder, Ctx const& ctx) {
        auto [value, next] = std::move(recorder.inner_).recv(ctx);
        return received_(recorder, std::move(value), std::move(next));
    }

    // A keyed message is its label word and then the value of its payload.
    // The transport of this send is a write of the word, and the event
    // records the message as a send, delivered unless the peer had
    // crashed.  The value step that follows is a plain send, and it records
    // one more Send event, of the payload.
    template <typename Inner, typename Hashing, typename Transport>
        requires is_send_v<typename Inner::protocol> && is_keyed_step_v<typename Inner::protocol>
              && (!ChannelPole<typename Inner::resource_type>)
              && WriteTransport<Transport, typename Inner::resource_type, LabelWord>
    [[nodiscard]] static constexpr auto send(Recorded<Inner, Hashing>&& recorder, Transport transport) {
        ::foundation::linear::lend_kept(transport);
        using Message = typename Inner::protocol::message_type;
        bool is_delivered = false;
        auto marked = detail::observed_write<LabelWord, typename Inner::resource_type>(
            std::move(transport), [&is_delivered]() noexcept { is_delivered = true; });
        auto result = std::move(recorder.inner_).send(std::move(marked));
        record_(recorder, detail::recording::event_for_send<Hashing, Message>(
                              recorder.self_, recorder.peer_,
                              is_delivered ? DeliveryFate::Delivered : DeliveryFate::LostToCrashedPeer));
        if constexpr (detail::recording::is_crash_send_shape<decltype(result)>::value) {
            // The crash decorator gives back the label word, not the message.
            using Wrapped = decltype(wrap_(recorder, std::move(result.next)));
            using Undelivered = typename detail::recording::is_crash_send_shape<decltype(result)>::payload;
            return CrashSend<Wrapped, Undelivered>{wrap_(recorder, std::move(result.next)),
                                                   std::move(result.undelivered)};
        } else {
            return wrap_(recorder, std::move(result));
        }
    }

    // The keyed receive reads the label word.  It gives the handle at the
    // value step, or past the message when the payload is void, and no
    // value.
    template <typename Inner, typename Hashing, typename Transport>
        requires is_recv_v<typename Inner::protocol> && is_keyed_step_v<typename Inner::protocol>
              && (!ChannelPole<typename Inner::resource_type>)
              && ReadTransport<Transport, typename Inner::resource_type, LabelWord>
    [[nodiscard]] static constexpr auto recv(Recorded<Inner, Hashing>&& recorder, Transport transport) {
        ::foundation::linear::lend_kept(transport);
        auto next = std::move(recorder.inner_).recv(std::move(transport));
        record_(recorder, detail::recording::event_for_recv<Hashing, typename Inner::protocol::message_type>(
                              recorder.self_, recorder.peer_));
        return wrap_(recorder, std::move(next));
    }

    // The crash record of a crash branch.
    template <typename Inner, typename Hashing>
        requires is_recv_v<typename Inner::protocol> && detail::recording::inner_can_detect_crash<Inner>
    [[nodiscard]] static constexpr auto recv(Recorded<Inner, Hashing>&& recorder) {
        auto [record, next] = std::move(recorder.inner_).recv();
        record_(recorder, SessionEvent::stop(recorder.self_, recorder.peer_, recorder.peer_,
                                             StopReasonKind::PeerCrashed, record.cause));
        return ::foundation::core::Record{record, wrap_(recorder, std::move(next))};
    }

    // A select over a pole of a channel takes only no_label, and the inner
    // handle takes no_label itself: the choice puts no word on the wire, so
    // it is delivered.
    template <std::size_t I, typename Inner, typename Hashing, typename Transport>
        requires is_select_v<typename Inner::protocol>
              && WriteTransport<Transport, typename Inner::resource_type, LabelWord>
              && (!ChannelPole<typename Inner::resource_type> || std::is_same_v<Transport, no_label_t>)
    [[nodiscard]] static constexpr auto select(Recorded<Inner, Hashing>&& recorder, Transport transport) {
        ::foundation::linear::lend_kept(transport);
        using Wire = detail::recording::wire_protocol_t<Inner>;
        static_assert(Wire::branch_count <= detail::recording::recordable_branch_limit,
                      "fixy::session::diagnostic [Recording_Branch_Lane_Too_Small]: the event records the branch "
                      "index in one byte, and this Select has more than 256 branches.");
        if constexpr (ChannelPole<typename Inner::resource_type>) {
            auto next = std::move(recorder.inner_).template select<I>(transport);
            return selected_<I, Inner, Hashing>(recorder, std::move(next), DeliveryFate::Delivered);
        } else {
            bool is_delivered = false;
            auto marked = detail::observed_write<LabelWord, typename Inner::resource_type>(
                std::move(transport), [&is_delivered]() noexcept { is_delivered = true; });
            auto next = std::move(recorder.inner_).template select<I>(std::move(marked));
            return selected_<I, Inner, Hashing>(
                recorder, std::move(next), is_delivered ? DeliveryFate::Delivered : DeliveryFate::LostToCrashedPeer);
        }
    }

    // The label reader is whatever the inner handle takes: a polling read
    // or a declared read of a word for a plain or checkpoint handle, and a
    // polling read for a crash-watched one.  The recorder hands the inner
    // handle a read of the same shape, keeps the word it read, and names
    // the branch that the word names in the protocol of the wire.
    template <typename Inner, typename Hashing, typename Reader, typename Handler>
        requires is_offer_v<typename Inner::protocol> && (!ChannelPole<typename Inner::resource_type>)
              && ReadTransport<Reader, typename Inner::resource_type, LabelWord>
    static constexpr auto branch(Recorded<Inner, Hashing>&& recorder, Reader reader, Handler handler) {
        ::foundation::linear::lend_kept(reader);
        using P = typename Inner::protocol;
        using Wire = detail::recording::wire_protocol_t<Inner>;
        constexpr std::size_t count = P::branch_count;
        static_assert(count <= detail::recording::recordable_branch_limit,
                      "fixy::session::diagnostic [Recording_Branch_Lane_Too_Small]: the event records the branch "
                      "index in one byte, and this Offer has more than 256 branches.");
        ::fixy::Option<LabelWord> word{};
        auto marked = detail::observed_read<LabelWord, typename Inner::resource_type>(
            std::move(reader), [&word](LabelWord read) noexcept { word = ::fixy::some(read); });
        // The closure owns the handler, the writer and the roles, so the step
        // holds no reference to the recorder.  The inner handle calls the
        // closure one time through the once door, and the closure calls the
        // handler one time through it, so the handler can hold a linear value
        // by move.
        return std::move(recorder.inner_)
            .branch(std::move(marked), [held = seat{std::move(recorder.writer_), recorder.self_, recorder.peer_},
                                        handler = std::move(handler), &word](auto next) mutable {
                using Next = decltype(next);
                // No word was read only when a crash-watched handle took the
                // crash branch.
                const bool has_word = word.is_some();
                const LabelWord read = std::move(word).value_or(LabelWord{});
                std::size_t taken = has_word ? branch_of_wire_word<Wire>(read) : no_branch;
                LabelWord label{};
                if (has_word && is_keyed_choice_v<Wire>) label = read;
                if constexpr (detail::recording::is_crash_watched_shape<Inner>::value) {
                    if constexpr (is_crash_branch_v<typename Next::protocol>) {
                        using PeerRole = typename Inner::peer_role;
                        taken = detail::crash::crash_branch_position(^^P, ^^PeerRole);
                        label = LabelWord{};
                    }
                }
                held.writer.record_now(
                    SessionEvent::offer(held.self, held.peer, BranchIndex{static_cast<std::uint8_t>(taken)}, label));
                record_passive_checkpoint_<Hashing, P>(held, taken, std::make_index_sequence<count>{});
                return ::foundation::linear::call_once(
                    std::move(handler),
                    Recorded<Next, Hashing>{std::move(next), std::move(held.writer), held.self, held.peer});
            });
    }
};

template <typename Inner, RecorderHashing Hashing>
class [[nodiscard]] Recorded {
    Inner inner_;
    // The one writer of the log.  Each step moves it to the recorder of
    // the successor.
    SessionEventWriter writer_;
    RoleTagId self_;
    RoleTagId peer_;

    // The one friend.  The door builds each recorder and does each step, so
    // no specialization of this template reaches another.
    friend class RecordingDoor;

    constexpr Recorded(Inner inner, SessionEventWriter writer, RoleTagId self, RoleTagId peer) noexcept
        : inner_{std::move(inner)}, writer_{std::move(writer)}, self_{self}, peer_{peer} {}

    void record_(SessionEvent event) { writer_.record_now(event); }

public:
    using inner_type = Inner;
    using protocol = typename Inner::protocol;
    using resource_type = typename Inner::resource_type;

    // The row-hash shape of a discipline carrier.  The inner handle folds
    // its own claim, so a recorder over a crash-watched handle keeps the
    // crash claim in its hash.
    using row_discipline = ::fixy::row_discipline::recorded;
    using row_payload = Inner;

    // A move stands in place, as the move of the handle inside does ("Place of
    // the code" of fixy/session/Handle.h).
    [[gnu::always_inline]] constexpr Recorded(Recorded&&) noexcept = default;
    [[gnu::always_inline]] constexpr Recorded& operator=(Recorded&&) noexcept = default;
    Recorded(const Recorded&) = delete("a recorded handle is linear, like the handle it wraps");
    Recorded& operator=(const Recorded&) = delete("a recorded handle is linear, like the handle it wraps");
    ~Recorded() = default;

    // The recorder hands the inner handle a write of the same shape as the
    // transport, which notes when the transport took the payload.  A payload
    // that no transport took, because the peer had crashed, is recorded as
    // lost to the crashed peer.  A write of a shape that the inner handle
    // refuses reaches the refusal of the inner handle.
    template <typename T, typename Transport>
        requires is_send_v<protocol> && (!is_keyed_step_v<protocol>) && (!ChannelPole<resource_type>)
              && WriteTransport<Transport, resource_type, typename protocol::message_type>
    [[nodiscard]] constexpr auto send(T&& value, Transport transport) && {
        ::foundation::linear::lend_kept(transport);
        return RecordingDoor::send(std::move(*this), std::forward<T>(value), std::move(transport));
    }

    template <typename T, typename Transport>
        requires is_send_v<protocol> && (!is_keyed_step_v<protocol>) && (!ChannelPole<resource_type>)
                  && (!WriteShape<Transport, resource_type, typename protocol::message_type>)
                  && (!::foundation::linear::LinearValue<typename protocol::message_type>)
    void send(T, Transport) && = delete("[Transport_Shape] a write either tries, as bool(Resource&, T&), and returns "
                                        "false with the value unchanged while it has no room, or declares its wait, "
                                        "as void(Resource&, T&&, fixy::session::watch::wait_scope&).  A write of "
                                        "another shape can wait where the watch of fixy/session/Watch.h does not see "
                                        "it." CRUCIBLE_LENT_RESOURCE_CURE);

    template <typename T, typename Transport>
        requires is_send_v<protocol> && (!is_keyed_step_v<protocol>) && (!ChannelPole<resource_type>)
                  && (!WriteShape<Transport, resource_type, typename protocol::message_type>)
                  && ::foundation::linear::LinearValue<typename protocol::message_type>
    void send(T, Transport) && = delete(CRUCIBLE_LINEAR_WRITE_REFUSAL);

    template <typename Transport>
        requires is_recv_v<protocol> && (!is_keyed_step_v<protocol>) && (!ChannelPole<resource_type>)
              && ReadTransport<Transport, resource_type, typename protocol::message_type>
    [[nodiscard]] constexpr auto recv(Transport transport) && {
        ::foundation::linear::lend_kept(transport);
        return RecordingDoor::recv(std::move(*this), std::move(transport));
    }

    template <typename Transport>
        requires is_recv_v<protocol> && (!is_keyed_step_v<protocol>) && (!ChannelPole<resource_type>)
                  && (!ReadShape<Transport, resource_type, typename protocol::message_type>)
    void recv(Transport) && = delete("[Transport_Shape] a read either polls, as fixy::Option<T>(Resource&), and "
                                     "returns no value while nothing is there, or declares its wait, as "
                                     "T(Resource&, fixy::session::watch::wait_scope&).  A read of another shape can "
                                     "wait where the watch of fixy/session/Watch.h does not see "
                                     "it." CRUCIBLE_LENT_RESOURCE_CURE);

    // A recorded session over a pole of a channel steps in the context of
    // the step, through the transport of the pole table, as the inner handle
    // does.
    template <typename Ctx, typename T>
        requires is_send_v<protocol> && (!is_keyed_step_v<protocol>)
              && PoleWritesIn<resource_type, Ctx, typename protocol::message_type>
    [[nodiscard]] constexpr auto send(Ctx const& ctx, T&& value) && {
        return RecordingDoor::send(std::move(*this), ctx, std::forward<T>(value));
    }

    template <typename First, typename Second>
        requires is_send_v<protocol> && (!is_keyed_step_v<protocol>) && ChannelPole<resource_type>
                  && (!PoleWritesIn<resource_type, std::remove_cvref_t<First>, typename protocol::message_type>)
    void send(First&&, Second&&) && = delete(
        "[Pole_Owns_Its_Transport] a session over a pole of a channel sends through the write that the pole table of "
        "its channel names (fixy/session/Admission.h).  Call send(ctx, value) with a context that the write of the "
        "table admits.  A transport of the caller would move the values of one channel in two ways.");

    template <typename Ctx>
        requires is_recv_v<protocol> && (!is_keyed_step_v<protocol>)
              && PoleReadsIn<resource_type, Ctx, typename protocol::message_type>
    [[nodiscard]] constexpr auto recv(Ctx const& ctx) && {
        return RecordingDoor::recv(std::move(*this), ctx);
    }

    template <typename Arg>
        requires is_recv_v<protocol> && (!is_keyed_step_v<protocol>) && ChannelPole<resource_type>
                  && (!PoleReadsIn<resource_type, std::remove_cvref_t<Arg>, typename protocol::message_type>)
    void recv(Arg&&) && = delete(
        "[Pole_Owns_Its_Transport] a session over a pole of a channel receives through the read that the pole table "
        "of its channel names (fixy/session/Admission.h), its member read<T>(ctx, pole).  Call recv(ctx) with a "
        "context that the read of the table admits.  A transport of the caller would move the values of one channel "
        "in two ways.");

    // A keyed message is its label word and then the value of its payload.
    // This send writes the word, and the value step that follows is a plain
    // send.
    template <typename Transport>
        requires is_send_v<protocol> && is_keyed_step_v<protocol> && (!ChannelPole<resource_type>)
              && WriteTransport<Transport, resource_type, LabelWord>
    [[nodiscard]] constexpr auto send(Transport transport) && {
        ::foundation::linear::lend_kept(transport);
        return RecordingDoor::send(std::move(*this), std::move(transport));
    }

    template <typename Arg>
        requires is_send_v<protocol> && is_keyed_step_v<protocol> && ChannelPole<resource_type>
    void send(Arg&&) && = delete(
        "[Pole_Owns_Its_Transport] a keyed send over a pole of a channel writes a label word, and the pole table of "
        "its channel (fixy/session/Admission.h) moves no label word.  The send needs a pole table that moves the "
        "label word.  A write of the caller would move the words of one channel in two ways.");

    template <typename Transport>
        requires is_send_v<protocol> && is_keyed_step_v<protocol> && (!ChannelPole<resource_type>)
                  && (!WriteShape<Transport, resource_type, LabelWord>)
    void send(Transport) && = delete(CRUCIBLE_WORD_WRITE_SHAPE_REFUSAL);

    // The keyed receive reads the label word.  It gives the handle at the
    // value step, or past the message when the payload is void, and no
    // value.
    template <typename Transport>
        requires is_recv_v<protocol> && is_keyed_step_v<protocol> && (!ChannelPole<resource_type>)
              && ReadTransport<Transport, resource_type, LabelWord>
    [[nodiscard]] constexpr auto recv(Transport transport) && {
        ::foundation::linear::lend_kept(transport);
        return RecordingDoor::recv(std::move(*this), std::move(transport));
    }

    template <typename Arg>
        requires is_recv_v<protocol> && is_keyed_step_v<protocol> && ChannelPole<resource_type>
    void recv(Arg&&) && = delete(
        "[Pole_Owns_Its_Transport] a keyed receive over a pole of a channel reads a label word, and the pole table of "
        "its channel (fixy/session/Admission.h) moves no label word.  The receive needs a pole table that moves the "
        "label word.  A read of the caller would move the words of one channel in two ways.");

    template <typename Transport>
        requires is_recv_v<protocol> && is_keyed_step_v<protocol> && (!ChannelPole<resource_type>)
                  && (!ReadShape<Transport, resource_type, LabelWord>)
    void recv(Transport) && = delete(CRUCIBLE_WORD_READ_SHAPE_REFUSAL);

    // The crash record of a crash branch.
    template <typename P = protocol>
        requires is_recv_v<P> && detail::recording::inner_can_detect_crash<Inner>
    [[nodiscard]] constexpr auto recv() && {
        return RecordingDoor::recv(std::move(*this));
    }

    // A select over a pole of a channel takes only no_label, as the select of
    // the inner handle does.
    template <std::size_t I, typename Transport>
        requires is_select_v<protocol> && WriteTransport<Transport, resource_type, LabelWord>
              && (!ChannelPole<resource_type> || std::is_same_v<Transport, no_label_t>)
    [[nodiscard]] constexpr auto select(Transport transport) && {
        ::foundation::linear::lend_kept(transport);
        return RecordingDoor::template select<I>(std::move(*this), std::move(transport));
    }

    template <std::size_t I, typename Transport>
        requires is_select_v<protocol> && WriteTransport<Transport, resource_type, LabelWord>
                  && ChannelPole<resource_type> && (!std::is_same_v<Transport, no_label_t>)
    void select(Transport) && = delete(
        "[Pole_Owns_Its_Transport] a select over a pole of a channel puts no label on the wire, because the pole "
        "table of its channel (fixy/session/Admission.h) moves no label word.  Call select<I>(no_label) on a pole that "
        "states the Local network.  A select with a label needs a pole table that moves the label word.");

    template <std::size_t I, typename Transport>
        requires is_select_v<protocol> && (!WriteShape<Transport, resource_type, LabelWord>)
    void select(Transport) && = delete(CRUCIBLE_WORD_WRITE_SHAPE_REFUSAL);

    // The label reader is whatever the inner handle takes: a polling read
    // or a declared read of a word for a plain or checkpoint handle, and a
    // polling read for a crash-watched one.  The recorder hands the inner
    // handle a read of the same shape, keeps the word it read, and names
    // the branch that the word names in the protocol of the wire.  The
    // handler stores no borrow outside its call, as in the branch of the
    // inner handle.
    template <typename Reader, typename Handler>
        requires is_offer_v<protocol> && (!ChannelPole<resource_type>)
              && ReadTransport<Reader, resource_type, LabelWord> && ::foundation::core::StoresNoBorrowOutside<Handler>
    constexpr auto branch(Reader reader, Handler handler) && {
        ::foundation::linear::lend_kept(reader);
        return RecordingDoor::branch(std::move(*this), std::move(reader), std::move(handler));
    }
    template <typename Reader, typename Handler>
        requires is_offer_v<protocol> && (!ChannelPole<resource_type>)
                  && ReadTransport<Reader, resource_type, LabelWord>
                  && (!::foundation::core::StoresNoBorrowOutside<Handler>)
    void branch(Reader, Handler) && = delete(CRUCIBLE_STORING_BODY_REFUSAL);

    template <typename Reader, typename Handler>
        requires is_offer_v<protocol> && ChannelPole<resource_type>
    void branch(Reader, Handler) && = delete(
        "[Pole_Owns_Its_Transport] a branch over a pole of a channel reads a label word, and the pole table of its "
        "channel (fixy/session/Admission.h) moves no label word: a select over a pole puts no label on the wire.  The "
        "branch needs a pole table that moves the label word.  A test picks a branch with pick_local<I>(ctx).");

    template <typename Reader, typename Handler>
        requires is_offer_v<protocol> && (!ChannelPole<resource_type>) && (!ReadShape<Reader, resource_type, LabelWord>)
    void branch(Reader, Handler) && = delete(CRUCIBLE_WORD_READ_SHAPE_REFUSAL);

    // The close gives what the close of the inner handle gives: the Resource,
    // or a Record of the Resource and the token of each tag that the End
    // handle holds.
    template <typename P = protocol>
        requires is_terminal_state_v<P> && detail::recording::inner_can_close<Inner>
    [[nodiscard]] constexpr typename detail::recording::close_of<Inner>::type close() && {
        record_(SessionEvent::close(self_, peer_));
        return std::move(inner_).close();
    }

    template <typename Reason>
        requires DetachReason<Reason> && EndsWithNoConsumer<resource_type>
    void detach(Reason reason) && {
        record_(SessionEvent::detach(self_, peer_, detail::recording::detach_kind<Reason>(),
                                     detail::recording::schema_hash_v<Hashing, Reason>));
        std::move(inner_).detach(reason);
    }
    template <typename Reason>
        requires DetachReason<Reason> && (!EndsWithNoConsumer<resource_type>)
    void detach(Reason) && = delete(CRUCIBLE_SESSION_DROPS_RESOURCE_REFUSAL);

    template <typename Reason>
        requires DetachReason<Reason>
    [[nodiscard]] resource_type detach_with_resource(Reason reason) && {
        record_(SessionEvent::detach(self_, peer_, detail::recording::detach_kind<Reason>(),
                                     detail::recording::schema_hash_v<Hashing, Reason>));
        return std::move(inner_).detach_with_resource(reason);
    }

    template <typename P = protocol>
        requires(!is_terminal_state_v<P>) && detail::recording::inner_can_crash<Inner>
    [[nodiscard]] resource_type crash(CrashCause cause) && {
        record_(SessionEvent::stop(self_, peer_, self_, StopReasonKind::LocalAbort, cause));
        return std::move(inner_).crash(cause);
    }

    [[nodiscard]] constexpr ShownResource<resource_type>& resource() & noexcept { return inner_.resource(); }
    [[nodiscard]] constexpr std::remove_reference_t<resource_type> const& resource() const& noexcept {
        return inner_.resource();
    }
};

// ── The mint ─────────────────────────────────────────────────────────

// The mint takes the one writer of a log (mint_session_event_writer of
// fixy/session/EventLog.h), so each recorded endpoint writes its own log.
template <typename H>
    requires RecordableHandle<H>
[[nodiscard]] constexpr auto mint_recorded_session(H handle, SessionEventWriter writer, RoleTagId self,
                                                   RoleTagId peer) noexcept {
    return RecordingDoor::make<H>(std::move(handle), std::move(writer), self, peer);
}

// The mint of a recorder of a persisted log, which the Cipher stores: it
// takes the writer of a persisted log, and its protocol reduces to numbers.
// A protocol with a type of no stable_number stops the build, and the
// refusal names the type and the family.
// The writer is a parameter of the template, so a call with the writer of a
// log in the memory of the process asks no number of its protocol.
template <typename H, typename Writer>
    requires std::same_as<Writer, PersistedSessionEventWriter> && RecordableHandle<H>
          && NumberedProtocol<typename H::protocol>
[[nodiscard]] constexpr auto mint_recorded_session(H handle, Writer writer, RoleTagId self, RoleTagId peer) noexcept {
    return RecordingDoor::make<H>(std::move(handle), std::move(writer), self, peer);
}

// A session over a pole that owes a consume binds to this overload, so the refusal gives its
// reason (RecordableHandle).
template <typename H, typename Writer>
    requires ChannelPole<typename H::resource_type> && (!EndsWithNoConsumer<typename H::resource_type>)
void mint_recorded_session(H, Writer, RoleTagId, RoleTagId) = delete(
    "[Recorder_Has_No_Exit_Of_A_Pole] a session over an end of a merge channel picks its branch through the pole "
    "table, and its send can tell that the receiver left.  The recorder has no event for either step.  Record "
    "each end of a wire in place of it (RecordableHandle of fixy/session/Recording.h).");

// A log alone gives no right to append: two recorders on one log append
// from two threads with no order.
template <typename H>
void mint_recorded_session(H, SessionEventLog&, RoleTagId, RoleTagId) =
    delete("[Event_Log_Needs_Its_Writer] mint_recorded_session takes the one writer of a log, not the log.  Mint the "
           "writer with mint_session_event_writer, and give each recorded endpoint a log of its own.");

// ── Replay of a choice ───────────────────────────────────────────────

// The branch of Choice that a recorded Select or Offer names, or no value
// when the event does not fit Choice.  The kind of the event must match
// the side of the choice, and the index must name a branch.  In a keyed
// choice the event must carry the label word of that branch, and zero for
// a branch that is no label.  In a positional choice the word must be
// zero.  An event that a recorder wrote before label words existed carries
// zero, so it does not replay against a keyed choice.  Complexity: linear
// in the branches of Choice.
template <typename Choice>
    requires(is_select_v<Choice> || is_offer_v<Choice>)
[[nodiscard]] constexpr ::fixy::Option<std::size_t> replayed_branch(const SessionEvent& event) noexcept {
    constexpr SessionOp expected = is_select_v<Choice> ? SessionOp::Select : SessionOp::Offer;
    if (event.op() != expected) return ::fixy::none;
    const std::size_t index = event.branch_index().raw();
    if (index >= Choice::branch_count) return ::fixy::none;
    const auto& words = detail::wire_words_v<Choice>;
    if constexpr (is_keyed_choice_v<Choice>) {
        const LabelWord expected_word = words[index].is_wired ? words[index].value : LabelWord{};
        if (event.label_word() != expected_word) return ::fixy::none;
    } else {
        if (event.label_word() != LabelWord{}) return ::fixy::none;
    }
    return ::fixy::some(index);
}

}  // namespace fixy::session
