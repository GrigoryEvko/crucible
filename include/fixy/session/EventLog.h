#pragma once

// A typed, append-only record of the operations a session did, in the
// order it did them, so that a run can be replayed step for step.
//
// ── The record ──────────────────────────────────────────────────────
//
// Each event is 72 bytes, so each segment of a log drains to durable
// storage as one block of bytes.  The layout and the byte values of each
// lane are fixed, so a stored log decodes unchanged.  Each kind of operation reads
// the two general lanes and the two control bytes in its own way.  The
// factories write each reading, and the accessors read it back.
//
// The fields are private.  A SessionEvent exists only through a factory
// or through decode_session_event, and both produce only valid events:
// a factory checks each enum argument against the enumerators, and the
// decoder checks each byte.  So every accessor is total: it never reads
// a byte that is not a value of its enum.
//
// ── Bytes from outside ──────────────────────────────────────────────
//
// decode_session_event is the only path from bytes to an event.  It
// refuses a short span, an operation byte that names no operation, a
// control byte outside the enum that the operation reads it as, a crash
// cause outside CrashCause, a threshold on a kind that carries none, and
// a padding byte that is not zero.  The allowed values come from the
// enumerators of each enum, found by reflection, so a new enumerator
// needs no second edit here.
//
// Without these checks, a corrupt or hostile log gives an enum value
// that no enumerator names, and replay dispatches on it.
//
// ── The lanes of a stored log ───────────────────────────────────────
//
//   * The crash lane holds a CrashCause (fixy/session/CrashCause.h).  A stored
//     log can hold the value 3 there, a crash graded "no throw", which is
//     a contradiction.  It decodes as CrashCause::Unknown.
//   * The checkpoint kinds Checkpoint_Base and Checkpoint_Rollback record
//     a choice that each endpoint made alone.  They decode, so a stored
//     log reads, but no factory writes them.  The coordinated primitives
//     of fixy/session/Checkpoint.h have their own kinds: CheckpointCommit,
//     CheckpointRoll and CheckpointAbort.
//   * The hand-off kinds EpochedDelegate and EpochedAccept carry an epoch
//     threshold and a generation threshold.  They decode with the two
//     thresholds, but no factory writes them.
//   * A Send and a Recv hold the reference of the image of their payload in
//     the same two lanes: the place of the image plus one, and its count of
//     bytes, or zero in both for a step with no image.  image_ref reads them,
//     and the decoder refuses a count with no place and a count above 32
//     bits.  Each other kind holds zero there.
//   * A send or a select to a crashed peer is recorded with the fate
//     LostToCrashedPeer in the control byte, so replay can tell a
//     message the peer got from one it never got.
//   * The schema hash is the stable type id of foundation/reflect/
//     Hash.h, of the spelling of the payload with each brand erased.  The
//     recorder of fixy/session/Recording.h gives it (default_schema_hash).
//   * A Select or an Offer of a keyed choice records the label word of
//     the branch in the schema lane, beside the index of the branch.  A
//     replay against a keyed choice needs the label word
//     (replayed_branch in fixy/session/Recording.h).
//
// ── One writer ──────────────────────────────────────────────────────
//
// A log has one writer: the SessionEventWriter that
// mint_session_event_writer gives.  A second mint for one log ends the
// process with Event_Log_Writer_Twice, so no two recorders append to one
// log from two threads.  The writer is move-only, and a recorder moves it
// from each handle to the next, so one handle at a time appends.  Each
// endpoint of a run records into its own log.
//
// The writer is the owner of the proof of the one writer of its log
// (foundation/SoleWriterProof.h).  It makes the proof in each append, for the
// list and the step counter of the one log that it names.  So the claim of the
// mint is the one test for a second writer, and no append tests for one.
//
// An append can allocate.  A step of a recorded session runs in a context with
// no Alloc, such as a foreground context.  So the mint of the writer takes the
// allocation capability, and the writer keeps it for its appends.
//
// ── The read of a log ───────────────────────────────────────────────
//
// A log keeps its events in a LiveList (foundation/core/LiveList.h).  Readers on
// other threads read the events that the writer published, while the writer
// appends.  Each read of a log reads one prefix of it: the events that the writer
// published before the read.  events() gives that prefix for more than one read.
// A log that a reader reads two times can have more events at the second read.
//
// No append moves an event, and none ends one, so a thread can keep a prefix, a
// reference to an event and a View of a segment across the appends, until the
// log ends.  A log has no drain, because a drain would take the events from a
// reader on another thread.  events().segments() gives each block of events to
// a store.
//
// merge_session_logs reads the logs of a run as one sequence: by step id,
// and for one step id in the order of the logs in its arguments, or in a View
// of their prefixes for a count of logs that the run knows.  It reads one
// prefix of each log, so the sequence depends on the events of the prefixes and
// on no schedule of the threads after them.  A loser tree takes ceil(log2 k)
// compares for each event of k logs.

#include <fixy/Mutation.h>
#include <fixy/session/CrashCause.h>
#include <fixy/session/LabelWord.h>
#include <fixy/session/StepId.h>

#include <foundation/ByteSeal.h>
#include <foundation/Linear.h>
#include <foundation/NoObject.h>
#include <foundation/Pinned.h>
#include <foundation/SoleWriterProof.h>
#include <foundation/algebra/lattices/CipherTierLattice.h>
#include <foundation/algebra/lattices/StrongCounterLattice.h>
#include <foundation/contracts/Pre.h>
#include <foundation/core/AllocTag.h>
#include <foundation/core/Array.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Fatal.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Convert.h>
#include <foundation/core/Heap.h>
#include <foundation/core/Id.h>
#include <foundation/core/LiveList.h>
#include <foundation/core/Number.h>
#include <foundation/core/Owner.h>
#include <foundation/core/Region.h>
#include <foundation/core/Scalar.h>
#include <foundation/core/SegmentList.h>
#include <foundation/core/Side.h>
#include <foundation/reflect/EnumName.h>
#include <foundation/reflect/Hash.h>

#include <compare>
#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <utility>

namespace fixy::session {

// ── Identifiers ─────────────────────────────────────────────────────
//
// Each identifier and each hash is a distinct type over a word, so a caller
// cannot swap two of them in silence.  An identifier is an Id of
// foundation/core/Id.h.  A hash is a Digest of the same header, because each
// value of a hash is a hash: a Digest has no niche.  A stored log keeps the
// word zero in a lane for "none", and the constant no_* of each type below
// names that word.
//
// The kinds of the identifiers that an event holds are empty classes with a
// definition, so the walk of a gate (foundation/core/TypeWalk.h) reads a type
// that holds an event, such as the cursor of a replay (fixy/session/
// Replay.h).

struct SessionTagKind final {};
struct RoleTagKind final {};
using SessionTagId = ::foundation::core::Id<SessionTagKind, std::uint64_t>;
using RoleTagId = ::foundation::core::Id<RoleTagKind, std::uint64_t>;
// The hash of a payload type.
using SchemaHash = ::foundation::core::Digest<struct SchemaHashKind>;
// The hash of a payload value.
using PayloadHash = ::foundation::core::Digest<struct PayloadHashKind>;
// The hash of the recovery path taken after a crash.
using RecoveryPathHash = ::foundation::core::Digest<struct RecoveryPathHashKind>;
// The hash of a protocol or of a saved state.
using StateHash = ::foundation::core::Digest<struct StateHashKind>;
// The hash of the permission set that a delegated session moves.
using InnerPermSetHash = ::foundation::core::Digest<struct InnerPermSetHashKind>;

// The session of a log that names none.
inline constexpr SessionTagId no_session_tag{std::uint64_t{0}};
// The role of an event that names none, such as a persistence event.
inline constexpr RoleTagId no_role{std::uint64_t{0}};
// The schema of an event that names none, such as a detach with no reason
// type.
inline constexpr SchemaHash no_schema_hash{std::uint64_t{0}};
// A payload value that the recorder did not hash.
inline constexpr PayloadHash no_payload_hash{std::uint64_t{0}};
// A stop that took no recovery path.
inline constexpr RecoveryPathHash no_recovery_path{std::uint64_t{0}};
// A checkpoint that saved no state.
inline constexpr StateHash no_saved_state{std::uint64_t{0}};
// A hand-off that moves no permission set.
inline constexpr InnerPermSetHash no_inner_perm_set{std::uint64_t{0}};

// The index of the branch that a Select or an Offer took, in the byte of the
// branch lane.  An Id of a byte keeps 255 as the empty value of its niche,
// so the count of the branches of a choice stays below 255.
using BranchIndex = ::foundation::core::Id<struct BranchKind, std::uint8_t>;

// The image of the payload of a send or a receive: its place in the image
// stream of its log, from zero, and its count of bytes.  A send or a receive
// holds the place plus one in its epoch lane and the count in its generation
// lane, and zero in both when the step has no image (the image of a step).
using ImageIndex = ::foundation::core::Id<struct ImageIndexKind, std::uint64_t>;
using ImageLength = ::foundation::core::Id<struct ImageLengthKind, std::uint32_t>;

struct ImageRef {
    ImageIndex index{std::uint64_t{0}};
    ImageLength length{std::uint32_t{0}};

    [[nodiscard]] constexpr bool operator==(ImageRef const& other) const noexcept = default;
};

// The least epoch and the least generation that an epoched hand-off asks
// for (foundation/algebra/lattices/StrongCounterLattice.h).
using ::foundation::algebra::lattices::EpochBound;
using ::foundation::algebra::lattices::GenerationBound;
// The label word of the branch that a Select or an Offer of a keyed choice
// took is a LabelWord of fixy/session/LabelWord.h.  It is zero in a
// positional choice, and for a branch that is no label.
// The step of an event is StepId of fixy/session/StepId.h.

// ── The control vocabulary ──────────────────────────────────────────

enum class SessionOp : std::uint8_t {
    Send = 1,
    Recv = 2,
    Select = 3,
    Offer = 4,
    Close = 5,
    Detach = 6,
    Stop = 7,
    Checkpoint_Base = 8,
    Checkpoint_Rollback = 9,
    Delegate = 10,
    Accept = 11,
    StorePending = 12,
    StoreCommitted = 13,
    LoadFromTier = 14,
    TierPromote = 15,
    TierDemote = 16,
    TierRestore = 17,
    EpochedDelegate = 18,
    EpochedAccept = 19,
    CheckpointCommit = 20,
    CheckpointRoll = 21,
    CheckpointAbort = 22,
};

enum class StopReasonKind : std::uint8_t {
    Unknown = 0,
    PeerCrashed = 1,
    LocalAbort = 2,
    Recovery = 3,
};

// The reading of the control byte for the two legacy checkpoint kinds.
enum class CheckpointChoice : std::uint8_t {
    Base = 1,
    Rollback = 2,
};

enum class DetachReasonKind : std::uint8_t {
    Unknown = 0,
    InfiniteLoopProtocol = 1,
    TransportClosedOutOfBand = 2,
    TestInstrumentation = 3,
    AsyncCancellation = 4,
    OwnerLifetimeBoundEarlyExit = 5,
};

// What happened to a message this endpoint sent or selected.
enum class DeliveryFate : std::uint8_t {
    Delivered = 0,
    LostToCrashedPeer = 1,
};

// Which side of a coordinated checkpoint label this endpoint was.
enum class CheckpointRole : std::uint8_t {
    Active = 0,
    Passive = 1,
};

using ::foundation::algebra::lattices::CipherTierTag;

// The place of a persistence event in the order of the events of its store:
// the next value of a count that the store keeps.  The store reads no clock
// for it, so two runs of one computation give the same places.
using CipherEventOrder = ::foundation::core::Id<struct CipherEventOrderTag, std::uint64_t>;

// The two roles of a tier in a persistence event.
namespace side {
// The tier that the event takes the content from.
struct SourceTier final {};
// The tier that the event puts the content in.
struct TargetTier final {};
}  // namespace side

using SourceTierOf = ::foundation::core::Side<side::SourceTier, CipherTierTag>;
using TargetTierOf = ::foundation::core::Side<side::TargetTier, CipherTierTag>;

namespace detail::event_log {

// True when the byte is the value of an enumerator of E.  It is the test of
// enum_from with no Option of E, which costs the compiler more than the test.
template <typename E>
[[nodiscard]] constexpr bool names_enumerator(std::uint8_t byte) noexcept {
    return ::foundation::core::detail::names_enumerator<E>(byte);
}

}  // namespace detail::event_log

[[nodiscard]] constexpr ::foundation::core::TextView session_op_name(SessionOp op) noexcept {
    return ::foundation::core::enum_name_text(op);
}

[[nodiscard]] constexpr bool session_op_is_cipher(SessionOp op) noexcept {
    return op == SessionOp::StorePending || op == SessionOp::StoreCommitted || op == SessionOp::LoadFromTier
        || op == SessionOp::TierPromote || op == SessionOp::TierDemote || op == SessionOp::TierRestore;
}

[[nodiscard]] constexpr bool session_op_commits_cipher_head(SessionOp op) noexcept {
    return op == SessionOp::StoreCommitted || op == SessionOp::TierPromote || op == SessionOp::TierDemote
        || op == SessionOp::TierRestore;
}

[[nodiscard]] constexpr bool session_op_is_epoched(SessionOp op) noexcept {
    return op == SessionOp::EpochedDelegate || op == SessionOp::EpochedAccept;
}

// The kinds of a hand-off of a session, which carry the hash of the
// protocol and of the permission set that the hand-off moves.
[[nodiscard]] constexpr bool session_op_is_handoff(SessionOp op) noexcept {
    return op == SessionOp::Delegate || op == SessionOp::Accept || session_op_is_epoched(op);
}

// ── Decoding ────────────────────────────────────────────────────────

enum class EventDecodeError : std::uint8_t {
    Truncated,
    UnknownOperation,
    ControlByteOutOfRange,
    BranchByteOutOfRange,
    CrashCauseOutOfRange,
    ThresholdOnPlainKind,
    NonZeroPadding,
    ImageLengthWithNoImage,
    ImageLengthOutOfRange,
};

inline constexpr std::size_t session_event_size = 72;

namespace detail::event_log {

// The step of the decoder that makes an event of a checked record (defined
// after the event).
class CheckedRecord;

// The record as bytes, with every control byte as a plain integer, so
// that reading a corrupt record creates no invalid enum value.
struct RawEvent {
    std::uint64_t step_id = 0;
    std::uint64_t session = 0;
    std::uint64_t from_role = 0;
    std::uint64_t to_role = 0;
    std::uint64_t payload_schema = 0;
    std::uint64_t payload_hash = 0;
    std::uint64_t epoch_threshold = 0;
    std::uint64_t generation_threshold = 0;
    std::uint8_t op = 0;
    std::uint8_t branch_index = 0;
    std::uint8_t reason_kind = 0;
    std::uint8_t crash_cause = 0;
    std::uint32_t padding = 0;
};

}  // namespace detail::event_log

// ── The event ───────────────────────────────────────────────────────

// No byte route builds an event.  The move assignment of the event is
// user-provided, so the event is not trivially copyable, and std::bit_cast
// refuses it.  The annotation no_start_over_bytes refuses a lifetime start over
// bytes (foundation/ByteSeal.h).  The one way from bytes to an event is
// decode_session_event, which checks each byte.  A byte_seal member would give
// the two refusals too, but it would make the copy assignment copy each lane by
// itself, in place of one copy of 72 bytes.
//
// The schema lane, the hash lane, the branch byte, the control byte and the
// two thresholds are raw words, because each kind reads them in its own way.
// The schema lane holds a schema hash, a label word, a stopped role, a
// protocol hash or the order of a persistence event.  Each factory takes the
// strong type of its reading, and each accessor gives it.  An accessor reads
// its lane only for a kind that has its reading, and a read for another kind
// ends the process (the precondition of the kind at its start).
class[[= ::foundation::lifetime::no_start_over_bytes{}]] SessionEvent {
    StepId step_id_{std::uint64_t{0}};
    SessionTagId session_{no_session_tag};
    RoleTagId from_role_{no_role};
    RoleTagId to_role_{no_role};
    std::uint64_t schema_lane_ = 0;
    std::uint64_t hash_lane_ = 0;
    std::uint64_t epoch_threshold_ = 0;
    std::uint64_t generation_threshold_ = 0;
    SessionOp op_ = SessionOp::Send;
    std::uint8_t branch_lane_ = 0;
    std::uint8_t reason_kind_ = 0;
    // The crash cause of a stop, and zero for each other kind.
    std::uint8_t crash_lane_ = 0;
    // No kind reads these four bytes, and each event holds zero in them.
    std::uint32_t padding_ = 0;

    constexpr SessionEvent() noexcept {}

    constexpr SessionEvent(SessionOp op, RoleTagId from, RoleTagId to, std::uint64_t schema, std::uint64_t payload,
                           std::uint8_t branch = 0, std::uint8_t reason = 0) noexcept
        : from_role_{from},
          to_role_{to},
          schema_lane_{schema},
          hash_lane_{payload},
          op_{op},
          branch_lane_{branch},
          reason_kind_{reason} {}

    // Writes the reference of an image to the two threshold lanes of a send
    // or a receive: the place plus one, and the count of bytes.  The last
    // place of a word has no place plus one, so it is no place of an image.
    constexpr void hold_image_(::foundation::core::Option<ImageRef> image) noexcept {
        image.match(
            [this](ImageRef held) noexcept {
                CRUCIBLE_FATAL_INVARIANT(held.index.raw() != ~std::uint64_t{0});
                epoch_threshold_ = held.index.raw() + 1;
                generation_threshold_ = held.length.raw();
            },
            [] noexcept {});
    }

    friend class SessionEventLog;
    friend class detail::event_log::CheckedRecord;

public:
    // The copy is trivial, so a copy of an event runs no code of it.  The move
    // assignment is the one user-provided member of the five, and it copies.
    // A default of it would make the event trivially copyable, and
    // std::bit_cast would then build an event from bytes that no session step
    // wrote.
    constexpr SessionEvent(const SessionEvent&) noexcept = default;
    constexpr SessionEvent& operator=(const SessionEvent&) noexcept = default;
    constexpr SessionEvent& operator=(SessionEvent&& other) noexcept { return *this = other; }
    constexpr ~SessionEvent() = default;

    // ── Factories ───────────────────────────────────────────────────

    // A send and a receive hold the reference of the image of their payload
    // in the two threshold lanes, or zero in both (the image of a step).
    [[nodiscard]] static constexpr SessionEvent
    send(RoleTagId self, RoleTagId peer, SchemaHash schema, PayloadHash payload = no_payload_hash,
         DeliveryFate fate = DeliveryFate::Delivered,
         ::foundation::core::Option<ImageRef> image = ::foundation::core::none) noexcept {
        CRUCIBLE_PRE(detail::event_log::names_enumerator<DeliveryFate>(static_cast<std::uint8_t>(fate)));
        SessionEvent event{
            SessionOp::Send, self, peer, schema.raw(), payload.raw(), 0, static_cast<std::uint8_t>(fate)};
        event.hold_image_(image);
        return event;
    }

    [[nodiscard]] static constexpr SessionEvent
    recv(RoleTagId self, RoleTagId peer, SchemaHash schema, PayloadHash payload = no_payload_hash,
         ::foundation::core::Option<ImageRef> image = ::foundation::core::none) noexcept {
        SessionEvent event{SessionOp::Recv, peer, self, schema.raw(), payload.raw()};
        event.hold_image_(image);
        return event;
    }

    // The label word goes to the schema lane.  It is zero in a positional
    // choice.
    [[nodiscard]] static constexpr SessionEvent select(RoleTagId self, RoleTagId peer, BranchIndex branch,
                                                       DeliveryFate fate = DeliveryFate::Delivered,
                                                       LabelWord label = {}) noexcept {
        CRUCIBLE_PRE(detail::event_log::names_enumerator<DeliveryFate>(static_cast<std::uint8_t>(fate)));
        return SessionEvent{
            SessionOp::Select, self, peer, std::to_underlying(label), 0, branch.raw(), static_cast<std::uint8_t>(fate)};
    }

    [[nodiscard]] static constexpr SessionEvent offer(RoleTagId self, RoleTagId peer, BranchIndex branch,
                                                      LabelWord label = {}) noexcept {
        return SessionEvent{SessionOp::Offer, peer, self, std::to_underlying(label), 0, branch.raw()};
    }

    [[nodiscard]] static constexpr SessionEvent close(RoleTagId self, RoleTagId peer) noexcept {
        return SessionEvent{SessionOp::Close, self, peer, 0, 0};
    }

    [[nodiscard]] static constexpr SessionEvent detach(RoleTagId self, RoleTagId peer, DetachReasonKind reason,
                                                       SchemaHash reason_schema = no_schema_hash) noexcept {
        CRUCIBLE_PRE(detail::event_log::names_enumerator<DetachReasonKind>(static_cast<std::uint8_t>(reason)));
        return SessionEvent{
            SessionOp::Detach, self, peer, reason_schema.raw(), 0, 0, static_cast<std::uint8_t>(reason)};
    }

    [[nodiscard]] static constexpr SessionEvent stop(RoleTagId self, RoleTagId peer, RoleTagId stopped,
                                                     StopReasonKind reason, CrashCause cause,
                                                     RecoveryPathHash recovery_path = no_recovery_path) noexcept {
        CRUCIBLE_PRE(detail::event_log::names_enumerator<StopReasonKind>(static_cast<std::uint8_t>(reason)));
        CRUCIBLE_PRE(detail::event_log::names_enumerator<CrashCause>(static_cast<std::uint8_t>(cause)));
        SessionEvent event{
            SessionOp::Stop, self, peer, stopped.raw(), recovery_path.raw(), 0, static_cast<std::uint8_t>(reason)};
        event.crash_lane_ = static_cast<std::uint8_t>(cause);
        return event;
    }

    // One event per endpoint for each coordinated checkpoint label.  The
    // role says whether this endpoint selected the label or received it.
    [[nodiscard]] static constexpr SessionEvent checkpoint_commit(RoleTagId self, RoleTagId peer, CheckpointRole role,
                                                                  StateHash saved_state = no_saved_state) noexcept {
        CRUCIBLE_PRE(detail::event_log::names_enumerator<CheckpointRole>(static_cast<std::uint8_t>(role)));
        return SessionEvent{SessionOp::CheckpointCommit,    self, peer, 0, saved_state.raw(), 0,
                            static_cast<std::uint8_t>(role)};
    }

    [[nodiscard]] static constexpr SessionEvent checkpoint_roll(RoleTagId self, RoleTagId peer,
                                                                CheckpointRole role) noexcept {
        CRUCIBLE_PRE(detail::event_log::names_enumerator<CheckpointRole>(static_cast<std::uint8_t>(role)));
        return SessionEvent{SessionOp::CheckpointRoll, self, peer, 0, 0, 0, static_cast<std::uint8_t>(role)};
    }

    [[nodiscard]] static constexpr SessionEvent checkpoint_abort(RoleTagId self, RoleTagId peer,
                                                                 CheckpointRole role) noexcept {
        CRUCIBLE_PRE(detail::event_log::names_enumerator<CheckpointRole>(static_cast<std::uint8_t>(role)));
        return SessionEvent{SessionOp::CheckpointAbort, self, peer, 0, 0, 0, static_cast<std::uint8_t>(role)};
    }

    [[nodiscard]] static constexpr SessionEvent
    delegate_handoff(RoleTagId sender, RoleTagId recipient, StateHash delegated_proto,
                     InnerPermSetHash inner_perm_set = no_inner_perm_set) noexcept {
        return SessionEvent{SessionOp::Delegate, sender, recipient, delegated_proto.raw(), inner_perm_set.raw()};
    }

    [[nodiscard]] static constexpr SessionEvent
    accept_handoff(RoleTagId recipient, RoleTagId sender, StateHash accepted_proto,
                   InnerPermSetHash inner_perm_set = no_inner_perm_set) noexcept {
        return SessionEvent{SessionOp::Accept, sender, recipient, accepted_proto.raw(), inner_perm_set.raw()};
    }

    // A persistence event.  The lanes hold the place of the event in the
    // order of the events of its store and the content hash, and the two
    // control bytes hold the source and target tiers.
    [[nodiscard]] static constexpr SessionEvent
    cipher_event(SessionOp op, StepId step, StateHash content, CipherEventOrder order,
                 SourceTierOf from_tier = SourceTierOf{CipherTierTag::Cold},
                 TargetTierOf to_tier = TargetTierOf{CipherTierTag::Cold}) noexcept {
        CRUCIBLE_PRE(session_op_is_cipher(op));
        CRUCIBLE_PRE(detail::event_log::names_enumerator<CipherTierTag>(static_cast<std::uint8_t>(from_tier.value())));
        CRUCIBLE_PRE(detail::event_log::names_enumerator<CipherTierTag>(static_cast<std::uint8_t>(to_tier.value())));
        SessionEvent event{op,
                           no_role,
                           no_role,
                           order.raw(),
                           content.raw(),
                           static_cast<std::uint8_t>(from_tier.value()),
                           static_cast<std::uint8_t>(to_tier.value())};
        event.step_id_ = step;
        return event;
    }

    // ── Accessors ───────────────────────────────────────────────────

    [[nodiscard]] constexpr StepId step_id() const noexcept { return step_id_; }
    [[nodiscard]] constexpr SessionTagId session() const noexcept { return session_; }
    [[nodiscard]] constexpr SessionOp op() const noexcept { return op_; }
    [[nodiscard]] constexpr RoleTagId from_role() const noexcept { return from_role_; }
    [[nodiscard]] constexpr RoleTagId to_role() const noexcept { return to_role_; }

    // The accessors below read a lane in the reading of the kinds that have
    // it.  A read for another kind ends the process: the precondition of the
    // kind at the start of each accessor.  Every answer is a value of its
    // enum.

    // The schema hash of a send, a receive and a detach.
    [[nodiscard]] constexpr SchemaHash payload_schema() const noexcept {
        CRUCIBLE_PRE(op_ == SessionOp::Send || op_ == SessionOp::Recv || op_ == SessionOp::Detach);
        return SchemaHash{schema_lane_};
    }
    // The hash of the payload of a send and a receive.
    [[nodiscard]] constexpr PayloadHash payload_hash() const noexcept {
        CRUCIBLE_PRE(op_ == SessionOp::Send || op_ == SessionOp::Recv);
        return PayloadHash{hash_lane_};
    }
    // The reference of the image of the payload of a send and a receive, or
    // none when the step has no image.  The two lanes of an image hold the
    // thresholds of an epoched hand-off, so only this accessor reads them for
    // a send and a receive, and only min_epoch and min_generation read them
    // for an epoched hand-off.
    [[nodiscard]] constexpr ::foundation::core::Option<ImageRef> image_ref() const noexcept {
        CRUCIBLE_PRE(op_ == SessionOp::Send || op_ == SessionOp::Recv);
        if (epoch_threshold_ == 0) return ::foundation::core::none;
        // A factory writes a length of 32 bits, and the decoder refuses a
        // longer one, so the narrow holds.
        return ::foundation::core::some(
            ImageRef{ImageIndex{epoch_threshold_ - 1},
                     ImageLength{::foundation::core::narrow<std::uint32_t>(generation_threshold_)
                                     .expect("the length of an image of an event fits 32 bits")}});
    }
    // True when this event records the same step as expected: each lane is
    // equal, apart from the step, the session, and the image reference of a
    // send or a receive.  A replay compares a recorded event with the event
    // that its step builds (fixy/session/Replay.h).
    [[nodiscard]] constexpr bool records_same_step(SessionEvent const& expected) const noexcept {
        bool const has_image_lanes = op_ == SessionOp::Send || op_ == SessionOp::Recv;
        bool const has_same_thresholds = has_image_lanes
                                      || (epoch_threshold_ == expected.epoch_threshold_
                                          && generation_threshold_ == expected.generation_threshold_);
        return op_ == expected.op_ && from_role_ == expected.from_role_ && to_role_ == expected.to_role_
            && schema_lane_ == expected.schema_lane_ && hash_lane_ == expected.hash_lane_
            && branch_lane_ == expected.branch_lane_ && reason_kind_ == expected.reason_kind_
            && crash_lane_ == expected.crash_lane_ && has_same_thresholds;
    }
    // The branch that a select or an offer took.
    [[nodiscard]] constexpr BranchIndex branch_index() const noexcept {
        CRUCIBLE_PRE(op_ == SessionOp::Select || op_ == SessionOp::Offer);
        return BranchIndex{branch_lane_};
    }
    [[nodiscard]] constexpr DeliveryFate delivery_fate() const noexcept {
        CRUCIBLE_PRE(op_ == SessionOp::Send || op_ == SessionOp::Select);
        return static_cast<DeliveryFate>(reason_kind_);
    }
    [[nodiscard]] constexpr LabelWord label_word() const noexcept {
        CRUCIBLE_PRE(op_ == SessionOp::Select || op_ == SessionOp::Offer);
        return LabelWord{schema_lane_};
    }
    [[nodiscard]] constexpr RoleTagId stopped_role() const noexcept {
        CRUCIBLE_PRE(op_ == SessionOp::Stop);
        return RoleTagId{schema_lane_};
    }
    [[nodiscard]] constexpr StopReasonKind stop_reason() const noexcept {
        CRUCIBLE_PRE(op_ == SessionOp::Stop);
        return static_cast<StopReasonKind>(reason_kind_);
    }
    [[nodiscard]] constexpr CrashCause crash_cause() const noexcept {
        CRUCIBLE_PRE(op_ == SessionOp::Stop);
        return static_cast<CrashCause>(crash_lane_);
    }
    [[nodiscard]] constexpr RecoveryPathHash recovery_path() const noexcept {
        CRUCIBLE_PRE(op_ == SessionOp::Stop);
        return RecoveryPathHash{hash_lane_};
    }
    [[nodiscard]] constexpr DetachReasonKind detach_reason() const noexcept {
        CRUCIBLE_PRE(op_ == SessionOp::Detach);
        return static_cast<DetachReasonKind>(reason_kind_);
    }
    [[nodiscard]] constexpr CheckpointRole checkpoint_role() const noexcept {
        CRUCIBLE_PRE(op_ == SessionOp::CheckpointCommit || op_ == SessionOp::CheckpointRoll
                     || op_ == SessionOp::CheckpointAbort);
        return static_cast<CheckpointRole>(reason_kind_);
    }
    [[nodiscard]] constexpr CheckpointChoice legacy_checkpoint_choice() const noexcept {
        CRUCIBLE_PRE(op_ == SessionOp::Checkpoint_Base || op_ == SessionOp::Checkpoint_Rollback);
        return static_cast<CheckpointChoice>(reason_kind_);
    }
    [[nodiscard]] constexpr StateHash saved_state() const noexcept {
        CRUCIBLE_PRE(op_ == SessionOp::CheckpointCommit);
        return StateHash{hash_lane_};
    }
    // The protocol hash and the permission set hash of a hand-off.
    [[nodiscard]] constexpr StateHash delegated_proto() const noexcept {
        CRUCIBLE_PRE(session_op_is_handoff(op_));
        return StateHash{schema_lane_};
    }
    [[nodiscard]] constexpr InnerPermSetHash inner_perm_set() const noexcept {
        CRUCIBLE_PRE(session_op_is_handoff(op_));
        return InnerPermSetHash{hash_lane_};
    }
    [[nodiscard]] constexpr EpochBound min_epoch() const noexcept {
        CRUCIBLE_PRE(session_op_is_epoched(op_));
        return EpochBound{epoch_threshold_};
    }
    [[nodiscard]] constexpr GenerationBound min_generation() const noexcept {
        CRUCIBLE_PRE(session_op_is_epoched(op_));
        return GenerationBound{generation_threshold_};
    }
    [[nodiscard]] constexpr StateHash cipher_content() const noexcept {
        CRUCIBLE_PRE(session_op_is_cipher(op_));
        return StateHash{hash_lane_};
    }
    [[nodiscard]] constexpr CipherEventOrder cipher_event_order() const noexcept {
        CRUCIBLE_PRE(session_op_is_cipher(op_));
        return CipherEventOrder{schema_lane_};
    }
    [[nodiscard]] constexpr CipherTierTag cipher_from_tier() const noexcept {
        CRUCIBLE_PRE(session_op_is_cipher(op_));
        return static_cast<CipherTierTag>(branch_lane_);
    }
    [[nodiscard]] constexpr CipherTierTag cipher_to_tier() const noexcept {
        CRUCIBLE_PRE(session_op_is_cipher(op_));
        return static_cast<CipherTierTag>(reason_kind_);
    }

    // The bytes, for a drain to durable storage.
    [[nodiscard]] constexpr ::foundation::core::FixedArray<std::byte, session_event_size> encode() const noexcept {
        detail::event_log::RawEvent raw{};
        raw.step_id = step_id_.raw();
        raw.session = session_.raw();
        raw.from_role = from_role_.raw();
        raw.to_role = to_role_.raw();
        raw.payload_schema = schema_lane_;
        raw.payload_hash = hash_lane_;
        raw.epoch_threshold = epoch_threshold_;
        raw.generation_threshold = generation_threshold_;
        raw.op = static_cast<std::uint8_t>(op_);
        raw.branch_index = branch_lane_;
        raw.reason_kind = reason_kind_;
        raw.crash_cause = crash_lane_;
        return __builtin_bit_cast(::foundation::core::FixedArray<std::byte, session_event_size>, raw);
    }
};

namespace detail::event_log {

// The enum the control byte of each kind is read as, and whether the
// branch byte and the crash lane carry a value.
[[nodiscard]] constexpr bool control_byte_valid(SessionOp op, std::uint8_t byte) noexcept {
    switch (op) {
        case SessionOp::Send:
        case SessionOp::Select:
            return names_enumerator<DeliveryFate>(byte);
        case SessionOp::Stop:
            return names_enumerator<StopReasonKind>(byte);
        case SessionOp::Detach:
            return names_enumerator<DetachReasonKind>(byte);
        case SessionOp::Checkpoint_Base:
            return byte == static_cast<std::uint8_t>(CheckpointChoice::Base);
        case SessionOp::Checkpoint_Rollback:
            return byte == static_cast<std::uint8_t>(CheckpointChoice::Rollback);
        case SessionOp::CheckpointCommit:
        case SessionOp::CheckpointRoll:
        case SessionOp::CheckpointAbort:
            return names_enumerator<CheckpointRole>(byte);
        case SessionOp::StorePending:
        case SessionOp::StoreCommitted:
        case SessionOp::LoadFromTier:
        case SessionOp::TierPromote:
        case SessionOp::TierDemote:
        case SessionOp::TierRestore:
            return names_enumerator<CipherTierTag>(byte);
        case SessionOp::Recv:
        case SessionOp::Offer:
        case SessionOp::Close:
        case SessionOp::Delegate:
        case SessionOp::Accept:
        case SessionOp::EpochedDelegate:
        case SessionOp::EpochedAccept:
        default:
            return byte == 0;
    }
}

// The check of the two threshold lanes of a record.  The lanes hold the
// thresholds of an epoched hand-off, the reference of an image of a send or a
// receive, and zero for each other kind.  An image of no place has no count of
// bytes, and a count of bytes fits 32 bits.
[[nodiscard]] constexpr ::foundation::core::Result<::foundation::core::Unit, EventDecodeError>
check_threshold_lanes(SessionOp op, std::uint64_t epoch_lane, std::uint64_t generation_lane) noexcept {
    if (op == SessionOp::Send || op == SessionOp::Recv) {
        if (epoch_lane == 0 && generation_lane != 0)
            return ::foundation::core::err(EventDecodeError::ImageLengthWithNoImage);
        if (generation_lane > ::foundation::core::max_of<std::uint32_t>)
            return ::foundation::core::err(EventDecodeError::ImageLengthOutOfRange);
        return ::foundation::core::Unit{};
    }
    if (!session_op_is_epoched(op) && (epoch_lane != 0 || generation_lane != 0))
        return ::foundation::core::err(EventDecodeError::ThresholdOnPlainKind);
    return ::foundation::core::Unit{};
}

[[nodiscard]] constexpr bool branch_byte_valid(SessionOp op, std::uint8_t byte) noexcept {
    if (op == SessionOp::Select || op == SessionOp::Offer) return true;
    if (session_op_is_cipher(op)) return names_enumerator<CipherTierTag>(byte);
    return byte == 0;
}

}  // namespace detail::event_log

[[nodiscard]] constexpr ::foundation::core::Result<SessionEvent, EventDecodeError>
decode_session_event(::foundation::core::View<std::byte const> bytes) noexcept;

namespace detail::event_log {

// The event of a record that the decoder checked.  The step is private and the
// decoder is its one friend, so no other code makes an event of bytes with no
// check.  The step has a class of its own, because the event names it as a
// friend.  An event cannot name the decoder there: the Result of the decoder
// needs the complete event.
class CheckedRecord final : ::foundation::NoObject<CheckedRecord> {
    friend constexpr auto ::fixy::session::decode_session_event(
        ::foundation::core::View<std::byte const> bytes) noexcept
        -> ::foundation::core::Result<SessionEvent, EventDecodeError>;

    [[nodiscard]] static constexpr SessionEvent event_of_(SessionOp op, RawEvent const& raw) noexcept {
        SessionEvent event{op,
                           RoleTagId{raw.from_role},
                           RoleTagId{raw.to_role},
                           raw.payload_schema,
                           raw.payload_hash,
                           raw.branch_index,
                           raw.reason_kind};
        event.step_id_ = StepId{raw.step_id};
        event.session_ = SessionTagId{raw.session};
        event.epoch_threshold_ = raw.epoch_threshold;
        event.generation_threshold_ = raw.generation_threshold;
        event.crash_lane_ = raw.crash_cause;
        return event;
    }
};

}  // namespace detail::event_log

// The event of the first session_event_size bytes.  Complexity: constant.
[[nodiscard]] constexpr ::foundation::core::Result<SessionEvent, EventDecodeError>
decode_session_event(::foundation::core::View<std::byte const> bytes) noexcept {
    CRUCIBLE_LET_ELSE(record, bytes.template window<session_event_size>(0),
                      ::foundation::core::err(EventDecodeError::Truncated));
    ::foundation::core::FixedArray<std::byte, session_event_size> block{};
    block.copy_from(record);
    const auto raw = __builtin_bit_cast(detail::event_log::RawEvent, block);

    CRUCIBLE_LET_ELSE(op, ::foundation::core::enum_from<SessionOp>(raw.op),
                      ::foundation::core::err(EventDecodeError::UnknownOperation));
    if (!detail::event_log::control_byte_valid(op, raw.reason_kind)) {
        return ::foundation::core::err(EventDecodeError::ControlByteOutOfRange);
    }
    if (!detail::event_log::branch_byte_valid(op, raw.branch_index)) {
        return ::foundation::core::err(EventDecodeError::BranchByteOutOfRange);
    }
    if (op == SessionOp::Stop) {
        // A stored log can hold 3 for a crash graded "no throw".  The byte
        // value is CrashCause::Unknown, so the log reads.
        if (!detail::event_log::names_enumerator<CrashCause>(raw.crash_cause))
            return ::foundation::core::err(EventDecodeError::CrashCauseOutOfRange);
    } else if (raw.crash_cause != 0) {
        return ::foundation::core::err(EventDecodeError::NonZeroPadding);
    }
    if (raw.padding != 0) return ::foundation::core::err(EventDecodeError::NonZeroPadding);
    return detail::event_log::check_threshold_lanes(op, raw.epoch_threshold, raw.generation_threshold)
        .map([op, &raw](::foundation::core::Unit) noexcept {
            return detail::event_log::CheckedRecord::event_of_(op, raw);
        });
}

// The decode of a whole block.  It stops at the first bad record and
// names its index, so a corrupt log never replays a prefix that looks
// complete.
struct EventLogDecodeFailure {
    std::size_t index = 0;
    EventDecodeError error = EventDecodeError::Truncated;
};

// The events take one allocation for the count of records.  Complexity:
// linear in the number of records.
[[nodiscard]] inline ::foundation::core::Result<::foundation::core::HeapArray<SessionEvent>, EventLogDecodeFailure>
decode_session_log(::foundation::core::Alloc allocation, ::foundation::core::View<std::byte const> bytes) noexcept {
    if (bytes.size() % session_event_size != 0) {
        return ::foundation::core::err(
            EventLogDecodeFailure{bytes.size() / session_event_size, EventDecodeError::Truncated});
    }
    ::foundation::core::HeapArray<SessionEvent> events = ::foundation::core::mint_heap_array(
        allocation,
        ::foundation::core::HeapCount<SessionEvent>::expect_fits(
            bytes.size() / session_event_size, "the events of a run of bytes are fewer than its bytes"),
        SessionEvent::close(no_role, no_role));
    // The index names the record that the loop decodes, so a refusal adds only
    // its error.
    EventLogDecodeFailure failure{};
    for (::foundation::core::View<std::byte const, session_event_size> const record :
         bytes.chunks<session_event_size>()) {
        bool const is_decoded = decode_session_event(record).match(
            [&events, &failure](SessionEvent event) noexcept {
                events.set(failure.index, event);
                return true;
            },
            [&failure](EventDecodeError error) noexcept {
                failure.error = error;
                return false;
            });
        if (!is_decoded) return ::foundation::core::err(failure);
        ++failure.index;
    }
    return events;
}

// ── The log ─────────────────────────────────────────────────────────

// The key that orders a log of events: the step of each event, in the
// ascending order of the steps.  A store that keeps its own log of events
// orders it with the same key, so both logs agree on what a step order is.
struct StepIdKeyFn {
    constexpr StepId operator()(const SessionEvent& event) const noexcept { return event.step_id(); }
};

namespace detail::event_log {

[[noreturn]] [[gnu::cold, gnu::noinline]] inline void abort_on_step_overflow() noexcept {
    ::foundation::core::fatal("fixy::session: the session event log minted its last step id.  A log holds at most "
                              "2^64 - 2 steps.  Start a new log.");
}

[[noreturn]] [[gnu::cold, gnu::noinline]] inline void abort_on_second_writer() noexcept {
    ::foundation::core::fatal(
        "fixy::session: diagnostic [Event_Log_Writer_Twice]: a second writer was minted for a session event log "
        "that already has one.  Two writers append from two threads with no order.  Give each endpoint a log of "
        "its own, and read the logs as one sequence with merge_session_logs.");
}

}  // namespace detail::event_log

class SessionEventWriter;

// The step counter is the ordering identity of the log, and readers on other
// threads read the log, so it does not move.  Only the one writer of the log
// appends (One writer, in the head of this header).
//
// Each member is one that two threads can write, or a const one that they read,
// so the log is Synchronized by its parts (foundation/Transfer.h).
//
// An event holds no borrow, no public member writes a log, and no code can move
// or assign one.  So a log states owns_its_storage{} of foundation/core/Owner.h,
// as its list does (the mark of the storage of LiveList.h).  A call that takes a
// log by reference then ends no borrow of it.  A log behind a pointer, such as in
// a Box, ends with that owner, and a call that can replace the Box ends each
// borrow of the log.
class [[nodiscard]][[= ::foundation::core::owns_its_storage{}]] SessionEventLog
    : ::foundation::Pinned<SessionEventLog> {
    // The proof of the one writer of the events and of the step counter.  Only
    // the writer of the log makes it (One writer).
    struct AppendRole final {};
    using writer_proof_ = ::foundation::SoleWriterProof<SessionEventWriter, AppendRole>;

    // The events, in the order of their steps (keeps_order_).
    ::foundation::core::LiveList<SessionEvent, writer_proof_> events_{};
    // The images of the payloads of the sends and the receives, each after the
    // one before, in the order of their events (the image of a step).
    ::foundation::core::LiveList<std::byte, writer_proof_> images_{};
    // The count of the images that the writer appended.
    ::foundation::core::Atomic<std::uint64_t, writer_proof_> image_count_{std::uint64_t{0}};
    SessionTagId const session_id_{no_session_tag};
    // The step of the last event that record_now stamped.
    ::foundation::core::Atomic<std::uint64_t, writer_proof_> last_step_{std::uint64_t{0}};
    // Set when the one writer of this log is minted.
    ::foundation::core::Atomic<bool> has_writer_{false};

    friend class SessionEventWriter;

    [[nodiscard]] StepId next_step_(writer_proof_ const& proof) noexcept {
        const std::uint64_t prior = last_step_.load_owned(proof);
        // The highest value of the word is the empty value of an Option of a
        // step, so the last step of a log is the value below it.
        if (prior >= ::foundation::core::max_of<std::uint64_t> - 1) [[unlikely]]
            detail::event_log::abort_on_step_overflow();
        last_step_.store_release(proof, prior + 1);
        return StepId{prior + 1};
    }

    // True when the log is empty, or the step of event is not less than the
    // step of the last event.
    [[nodiscard]] bool keeps_order_(SessionEvent const& event) const noexcept {
        return events_.prefix().last().match(
            [&event](auto last) noexcept { return StepIdKeyFn{}(event) >= StepIdKeyFn{}(*last); },
            [] noexcept { return true; });
    }

    void record_(writer_proof_ const& proof, ::foundation::core::Alloc allocation, SessionEvent const& event) noexcept {
        CRUCIBLE_PRE(keeps_order_(event));
        events_.append(proof, allocation, event);
    }

    // Appends an event whose step the caller chose, and moves the step counter
    // to that step, so the next record_now stamps the step after it.  The
    // order of the log holds the counter at or above each step before it, so
    // the counter does not go backward.
    void record_at_(writer_proof_ const& proof, ::foundation::core::Alloc allocation,
                    SessionEvent const& event) noexcept {
        record_(proof, allocation, event);
        last_step_.store_release(proof, event.step_id_.raw());
    }

    // Stamps the event of the caller with the next step and the session, and
    // appends it.
    void record_now_(writer_proof_ const& proof, ::foundation::core::Alloc allocation, SessionEvent& event) noexcept {
        event.step_id_ = next_step_(proof);
        event.session_ = session_id_;
        record_(proof, allocation, event);
    }

    // Appends the image of the payload of a send or a receive, gives the event
    // the reference of the image, and then stamps and appends the event.  The
    // image is published before its event, so a reader that sees the event
    // sees its image.  A count of bytes above 32 bits ends the process.
    void record_now_with_image_(writer_proof_ const& proof, ::foundation::core::Alloc allocation, SessionEvent& event,
                                ::foundation::core::View<std::byte const> image) noexcept {
        CRUCIBLE_PRE(event.op_ == SessionOp::Send || event.op_ == SessionOp::Recv);
        CRUCIBLE_PRE(event.epoch_threshold_ == 0 && event.generation_threshold_ == 0);
        const std::uint32_t length = ::foundation::core::narrow<std::uint32_t>(image.size())
                                         .expect("fixy::session: a payload image holds at most 2^32 - 1 bytes");
        const std::uint64_t index = image_count_.load_owned(proof);
        images_.append_each(proof, allocation, image);
        image_count_.store_release(proof, index + 1);
        event.hold_image_(::foundation::core::some(ImageRef{ImageIndex{index}, ImageLength{length}}));
        record_now_(proof, allocation, event);
    }

    // Appends the image of an event whose step the caller chose, gives the
    // event the reference of the image in this log, and appends the event as
    // record_at_ does.  The event of a send or a receive names its image in
    // the log that it came from, and the length of the image must be the
    // length that it names.
    void record_at_with_image_(writer_proof_ const& proof, ::foundation::core::Alloc allocation, SessionEvent& event,
                               ::foundation::core::View<std::byte const> image) noexcept {
        CRUCIBLE_PRE(event.op_ == SessionOp::Send || event.op_ == SessionOp::Recv);
        CRUCIBLE_PRE(event.epoch_threshold_ != 0 && event.generation_threshold_ == image.size());
        const std::uint64_t index = image_count_.load_owned(proof);
        images_.append_each(proof, allocation, image);
        image_count_.store_release(proof, index + 1);
        event.epoch_threshold_ = index + 1;
        record_at_(proof, allocation, event);
    }

public:
    using event_type = SessionEvent;
    using events_type = ::foundation::core::SegmentPrefix<SessionEvent const>;

    explicit SessionEventLog(SessionTagId id = no_session_tag) noexcept : session_id_{id} {}

    // The deletion states its reason, so a copy gives one error.  An
    // implicit deletion would also list each member that cannot copy.
    SessionEventLog(const SessionEventLog&) =
        delete("the step counter is the ordering identity of a session event log, and a copy would fork the counter");
    SessionEventLog& operator=(const SessionEventLog&) = delete(
        "a session event log takes no assignment: it would end the events that a reader on another thread reads");
    ~SessionEventLog() = default;

    [[nodiscard]] SessionTagId session() const noexcept { return session_id_; }
    [[nodiscard]] std::size_t size() const noexcept { return events_.prefix().size(); }
    [[nodiscard]] bool empty() const noexcept { return size() == 0; }

    // An event of the log.  An index at or past size() ends the process, and so
    // does the last event of an empty log.
    [[nodiscard]] SessionEvent const& operator[](std::size_t index) const& noexcept {
        return *events_.prefix().get(index).expect("an index of a session event log is below its count");
    }
    [[nodiscard]] SessionEvent const& back() const& noexcept {
        return *events_.prefix().last().expect("a session event log whose last event is read holds an event");
    }
    void operator[](std::size_t index) const&& = delete(CRUCIBLE_LOG_TEMPORARY_REFUSAL);
    void back() const&& = delete(CRUCIBLE_LOG_TEMPORARY_REFUSAL);

    // The events that the writer published, in the order of the appends, for
    // each read of one prefix: get, the loop, the walk and the walk of the
    // segments (the read of a log).
    [[nodiscard]] events_type events() const& noexcept { return events_.prefix(); }
    void events() const&& = delete(CRUCIBLE_LOG_TEMPORARY_REFUSAL);

    // The bytes of the images that the writer published, each image after the
    // one before (the image of a step).  An event that holds an ImageRef names
    // its image by its place among the images and its count of bytes, and a
    // reader of the images finds the image of the k-th place after the bytes of
    // the k images before it.
    using images_type = ::foundation::core::SegmentPrefix<std::byte const>;
    [[nodiscard]] images_type images() const& noexcept { return images_.prefix(); }
    void images() const&& = delete(CRUCIBLE_LOG_TEMPORARY_REFUSAL);
};

// The one writer of one session event log.  Only mint_session_event_writer
// builds it, and each log has one, so no two recorders append to one log.
// The writer is move-only: a recorder moves it from each handle to the
// next, so one handle at a time appends.  A moved-from writer names no log,
// and an append through it ends the process, in each build and under each
// contract semantic.  The writer makes the proof of the one writer only for the
// list and the step counter of the log that it names.
//
// The move constructor is user-provided, so the class is not trivially
// copyable and std::bit_cast cannot build one.
class [[nodiscard]] SessionEventWriter {
    SessionEventLog* log_ = nullptr;
    // The allocation capability of the mint, which shows that an append can
    // allocate.  It has no initializer, because an allocation tag has no public
    // default constructor, and the one constructor sets it.
    [[no_unique_address]] ::foundation::core::Alloc allocation_;

    constexpr SessionEventWriter(::foundation::core::Alloc allocation, SessionEventLog& log) noexcept
        : log_{&log}, allocation_{allocation} {}

    // Claims the one writer of a log.  A second claim for the same log ends
    // the process with Event_Log_Writer_Twice.
    [[nodiscard]] static SessionEventWriter claim_(::foundation::core::Alloc allocation,
                                                   SessionEventLog& log) noexcept {
        if (log.has_writer_.exchange_acq_rel(true)) [[unlikely]]
            detail::event_log::abort_on_second_writer();
        // The first segment of each list opens here, so the first step of a
        // session allocates nothing.
        log.events_.reserve_first_segment(SessionEventLog::writer_proof_{}, allocation);
        log.images_.reserve_first_segment(SessionEventLog::writer_proof_{}, allocation);
        return SessionEventWriter{allocation, log};
    }

    friend SessionEventWriter mint_session_event_writer(::foundation::core::Alloc allocation,
                                                        SessionEventLog& log) noexcept;

public:
    constexpr SessionEventWriter(SessionEventWriter&& other) noexcept
        : log_{other.log_}, allocation_{other.allocation_} {
        other.log_ = nullptr;
    }
    constexpr SessionEventWriter& operator=(SessionEventWriter&& other) noexcept {
        SessionEventLog* const taken = other.log_;
        other.log_ = nullptr;
        log_ = taken;
        return *this;
    }
    SessionEventWriter(const SessionEventWriter&) =
        delete("a session event log has one writer, and a copy is a second");
    SessionEventWriter&
    operator=(const SessionEventWriter&) = delete("a session event log has one writer, and a copy is a second");
    constexpr ~SessionEventWriter() = default;

    // Stamps the next step and the session of the log, then appends.
    void record_now(SessionEvent event) noexcept {
        CRUCIBLE_FATAL_INVARIANT(log_ != nullptr);
        log_->record_now_(SessionEventLog::writer_proof_{}, allocation_, event);
    }

    // Appends the image of the payload of a send or a receive, then stamps
    // the next step and the session of the log, gives the event the reference
    // of the image, and appends it.  The event holds no image reference
    // before the call.
    void record_now(SessionEvent event, ::foundation::core::View<std::byte const> image) noexcept {
        CRUCIBLE_FATAL_INVARIANT(log_ != nullptr);
        log_->record_now_with_image_(SessionEventLog::writer_proof_{}, allocation_, event, image);
    }

    // Appends an event whose step the caller chose, for a replay from a
    // snapshot.  The step must not go backward.  The next record_now stamps
    // the step after it, so a log goes on from a snapshot with live steps.
    void record(SessionEvent event) noexcept {
        CRUCIBLE_FATAL_INVARIANT(log_ != nullptr);
        log_->record_at_(SessionEventLog::writer_proof_{}, allocation_, event);
    }

    // Appends the image of a send or a receive whose step the caller chose,
    // then the event, with the reference of the image in this log.  The event
    // names an image of the same length in the log that it came from.
    void record(SessionEvent event, ::foundation::core::View<std::byte const> image) noexcept {
        CRUCIBLE_FATAL_INVARIANT(log_ != nullptr);
        log_->record_at_with_image_(SessionEventLog::writer_proof_{}, allocation_, event, image);
    }
};

// Mints the one writer of a log.  The writer keeps the allocation capability,
// and each of its appends can allocate.  A log that has no writer takes none, so
// a log that a program only reads needs no capability.  A second mint for the
// same log ends the process with Event_Log_Writer_Twice.
[[nodiscard]] inline SessionEventWriter mint_session_event_writer(::foundation::core::Alloc allocation,
                                                                  SessionEventLog& log) noexcept {
    return SessionEventWriter::claim_(allocation, log);
}

void mint_session_event_writer(::foundation::core::Alloc, const SessionEventLog&) noexcept = delete(
    "[Event_Log_Writer_From_Const_Log] a const log is a view of the record, and a view gives no right to "
    "append.  Mint the writer from the log that this endpoint owns.");

void mint_session_event_writer(::foundation::core::Alloc, SessionEventLog&&) noexcept = delete(
    "[Event_Log_Writer_From_Temporary_Log] the log is a temporary.  The writer keeps its address, so the log "
    "must outlive each handle that records into it.");

// A log that the Cipher gives back: the events of a persisted log and the
// images of their payloads, read from the store in the order of their steps.
// Each image takes the next place of the images of this log, so a replay
// reads the images in the order of the events, as in the log of the record.
// A replay over it hashes by number, as the recorder of the log did, and the
// Cipher takes no restored log, so a restored log adds nothing to the store.
class [[nodiscard]] RestoredSessionEventLog : ::foundation::Pinned<RestoredSessionEventLog> {
    SessionEventLog log_;
    SessionEventWriter writer_;

public:
    using event_type = SessionEvent;
    using events_type = SessionEventLog::events_type;
    using images_type = SessionEventLog::images_type;

    RestoredSessionEventLog(::foundation::core::Alloc allocation, SessionTagId id) noexcept
        : log_{id}, writer_{mint_session_event_writer(allocation, log_)} {}

    // Appends an event read from the store, with its own step.  The steps
    // keep their order, as each append of a log asks.
    void restore(SessionEvent const& event) noexcept { writer_.record(event); }

    // Appends the image of a send or a receive read from the store, then its
    // event, with its own step.  The event names an image of the length of
    // image.
    void restore(SessionEvent const& event, ::foundation::core::View<std::byte const> image) noexcept {
        writer_.record(event, image);
    }

    [[nodiscard]] SessionTagId session() const noexcept { return log_.session(); }
    [[nodiscard]] std::size_t size() const noexcept { return log_.size(); }
    [[nodiscard]] bool empty() const noexcept { return log_.empty(); }

    [[nodiscard]] events_type events() const& noexcept { return log_.events(); }
    void events() const&& = delete(CRUCIBLE_LOG_TEMPORARY_REFUSAL);
    [[nodiscard]] images_type images() const& noexcept { return log_.images(); }
    void images() const&& = delete(CRUCIBLE_LOG_TEMPORARY_REFUSAL);
};

// ── The reader of the logs of a run ──────────────────────────────────

namespace detail::event_log {

// The head of one log in a merge: the step of its next event, the place of
// that event, and the count of the events of the prefix that the merge reads.
struct MergeHead {
    StepId step{std::uint64_t{0}};
    std::size_t next = 0;
    std::size_t count = 0;

    [[nodiscard]] constexpr bool has_event() const noexcept { return next != count; }
};

// True when the head of the log at place left goes before the head of the
// log at place right: a log with no event goes last, the least step goes
// first, and a tie of steps keeps the earlier log.  The order is total, so a
// merge by it is the merge of a scan that takes the first least head.
[[nodiscard]] constexpr bool goes_first(MergeHead const& left_head, std::size_t left, MergeHead const& right_head,
                                        std::size_t right) noexcept {
    if (!left_head.has_event()) return false;
    if (!right_head.has_event()) return true;
    if (left_head.step < right_head.step) return true;
    if (right_head.step < left_head.step) return false;
    return left < right;
}

// The head of a log at the place next of its prefix.  The merge reads the
// event after the head only when that log wins again, about k events later in
// a merge of k logs.  So the head asks the cache for the two lines of that
// event now, and the later read of the event and of its step finds them.  An
// event takes 72 bytes, so it can lie on two lines.  The hint changes no
// value.
[[nodiscard]] inline MergeHead head_at(SessionEventLog::events_type const& log, std::size_t next) noexcept {
    MergeHead head{StepId{std::uint64_t{0}}, next, log.size()};
    if (!head.has_event()) return head;
    head.step = log.get(next).expect("a head with an event lies in its prefix")->step_id();
    if (next + 1 < head.count) {
        SessionEvent const& after = *log.get(next + 1).expect("the event after a head lies in its prefix");
        ::foundation::core::prefetch<::foundation::core::PrefetchAccess::read, 3>(after);
        ::foundation::core::prefetch_byte<::foundation::core::PrefetchAccess::read, 3, sizeof(SessionEvent) - 1>(after);
    }
    return head;
}

}  // namespace detail::event_log

// The events of the prefixes of some logs as one sequence: by step id, and for
// one step id in the order of the prefixes.  Each log has one writer and steps
// that do not decrease, so the sequence depends on no schedule of the threads.
// The caller reads each prefix (events() of each log) before the merge, so a
// writer can append to its log at the same time, and the sequence does not
// hold the events of those appends.
//
// The merge plays a loser tree (Knuth, TAOCP vol. 3, 5.4.1) over the k logs.
// Each inner node holds the log that lost the match at the node, and the root
// gives the log whose head goes first (goes_first).  The tree takes the event
// of that log and plays the next head of the log up the path of its leaf, one
// match at each node.  goes_first is a total order, so each output is the
// least head, as a scan of each head gives it.
//
// The events take one allocation, and the heads and the nodes take three more,
// each of O(k).  The array builds each event in its place, so no event is
// written two times.  Complexity: O(k) for the build, and ceil(log2 k)
// matches for each of the n events.
[[nodiscard]] inline ::foundation::core::HeapArray<SessionEvent>
merge_session_logs(::foundation::core::Alloc allocation,
                   ::foundation::core::View<SessionEventLog::events_type const> logs) noexcept {
    using detail::event_log::MergeHead;
    std::size_t const log_count = logs.size();
    std::size_t total = 0;
    ::foundation::core::HeapArray<MergeHead> heads = ::foundation::core::mint_heap_array_with<MergeHead>(
        allocation,
        ::foundation::core::HeapCount<MergeHead>::expect_fits(log_count, "the heads of the logs of a run fit a layout"),
        [&logs, &total](std::size_t place) noexcept {
            MergeHead const head =
                detail::event_log::head_at(*logs.get(place).expect("a place of a head names a log"), 0);
            total += head.count;
            return head;
        });
    if (total == 0) {
        return ::foundation::core::mint_heap_array(allocation,
                                                   ::foundation::core::HeapCount<SessionEvent>::constant<0>(),
                                                   SessionEvent::close(no_role, no_role));
    }

    auto const head_of = [&heads](std::size_t log) noexcept -> MergeHead const& {
        return *heads.get(log).expect("a log of the tree has a head");
    };
    // The winner of each node of the build: the leaf of log i at k + i, and
    // each inner node at 1 to k - 1, whose two children are 2 * node and
    // 2 * node + 1.  The loser of each inner node stays in losers.
    ::foundation::core::HeapArray<std::size_t> winners = ::foundation::core::mint_heap_array(
        allocation,
        ::foundation::core::HeapCount<std::size_t>::expect_fits(
            2 * log_count, "the nodes of the tree of the logs of a run fit a layout"),
        std::size_t{0});
    ::foundation::core::HeapArray<std::size_t> losers = ::foundation::core::mint_heap_array(
        allocation,
        ::foundation::core::HeapCount<std::size_t>::expect_fits(
            log_count, "the inner nodes of the tree of the logs of a run fit a layout"),
        std::size_t{0});
    for (std::size_t log = 0; log < log_count; ++log)
        winners.set(log_count + log, log);
    for (std::size_t node = log_count - 1; node >= 1; --node) {
        std::size_t const left = *winners.get(2 * node).expect("a child of an inner node lies in the build");
        std::size_t const right = *winners.get(2 * node + 1).expect("a child of an inner node lies in the build");
        bool const is_left_first = detail::event_log::goes_first(head_of(left), left, head_of(right), right);
        winners.set(node, is_left_first ? left : right);
        losers.set(node, is_left_first ? right : left);
    }
    std::size_t winner = *winners.get(1).expect("the root of the build lies in it");

    // The array builds each event in its place, in the order of the places,
    // so each call takes the event of the winner and plays the next head of
    // the winner up the path of its leaf.
    return ::foundation::core::mint_heap_array_with<SessionEvent>(
        allocation,
        ::foundation::core::HeapCount<SessionEvent>::expect_fits(total, "the events of the logs of a run fit a layout"),
        [&logs, &heads, &losers, &winner, &head_of, log_count](std::size_t /*place*/) noexcept {
            MergeHead const taken = head_of(winner);
            SessionEventLog::events_type const& log = *logs.get(winner).expect("the winner names a log");
            SessionEvent const event = *log.get(taken.next).expect("the winner of the tree has an event");
            heads.set(winner, detail::event_log::head_at(log, taken.next + 1));
            for (std::size_t node = (winner + log_count) / 2; node >= 1; node /= 2) {
                std::size_t const held = *losers.get(node).expect("a node of a path lies in the tree");
                if (detail::event_log::goes_first(head_of(held), held, head_of(winner), winner)) {
                    losers.set(node, winner);
                    winner = held;
                }
            }
            return event;
        });
}

// The events of `first` and `rest` as one sequence, as the merge of their
// prefixes gives it, in the order of the arguments.  Each argument after the
// first is a log too: the list of the prefixes below refuses another type.
template <typename... Rest>
[[nodiscard]] ::foundation::core::HeapArray<SessionEvent>
merge_session_logs(::foundation::core::Alloc allocation, const SessionEventLog& first, const Rest&... rest) noexcept {
    ::foundation::core::FixedArray<SessionEventLog::events_type, 1 + sizeof...(Rest)> const prefixes{first.events(),
                                                                                                     rest.events()...};
    return merge_session_logs(allocation, prefixes.view());
}

}  // namespace fixy::session
