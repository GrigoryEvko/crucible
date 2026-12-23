// The compile-time checks of fixy/session/EventLog.h.

#include <fixy/session/EventLog.h>

#include <foundation/Lifetime.h>
#include <foundation/Transfer.h>
#include <foundation/core/AllocTag.h>
#include <foundation/core/CaptureStore.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Domain.h>
#include <foundation/core/LendTable.h>
#include <foundation/core/Owner.h>
#include <foundation/core/Region.h>
#include <foundation/reflect/Annotation.h>
#include <foundation/core/Array.h>
#include <foundation/reflect/EnumPins.h>

#include <cstddef>

namespace fixy::session {

namespace detail::event_log {

static_assert(sizeof(RawEvent) == session_event_size);
static_assert(offsetof(RawEvent, crash_cause) == 67 && offsetof(RawEvent, padding) == 68,
              "the crash lane of the wire record is byte 67, and its padding is the four bytes after it");

}  // namespace detail::event_log

static_assert(sizeof(SessionEvent) == session_event_size,
              "SessionEvent must be exactly 72 bytes, because durable storage and the decoder read that record size.");
static_assert(!std::is_trivially_copyable_v<SessionEvent>,
              "SessionEvent must not be trivially copyable, or std::bit_cast builds an event that no session step "
              "wrote.  encode() and decode_session_event are the byte routes.");
static_assert(std::is_trivially_copy_constructible_v<SessionEvent> && std::is_trivially_copy_assignable_v<SessionEvent>
                  && std::is_trivially_destructible_v<SessionEvent>,
              "the copies of SessionEvent must be trivial, so a copy is one copy of 72 bytes and runs no code.");
static_assert(!std::is_trivially_move_assignable_v<SessionEvent> && std::is_nothrow_move_assignable_v<SessionEvent>,
              "the move assignment of SessionEvent must stay user-provided.  A default of it makes the event trivially "
              "copyable, and std::bit_cast then builds an event.");
static_assert(!::foundation::lifetime::ImplicitLifetimeThroughout<SessionEvent>,
              "the checked lifetime start must refuse SessionEvent, or a start over a buffer builds an event that no "
              "session step wrote.");
static_assert(::foundation::core::HoldsNoBorrow<SessionEvent>,
              "an event must hold no borrow, so a copy of it outlives its log.");

namespace detail::event_log_checks {

using ::foundation::core::StoresNoBorrowOutside;
using Events = ::foundation::core::View<SessionEvent const>;

// The bodies of a frame door that reach a log.  The store check reads only the
// events of a log, so a log by reference and a writer by value are no borrow
// slots.  A View of events by value stays in the body.  A View by reference is
// a slot that the caller reads after the frame, and a writer by reference holds
// the address of its log, which the caller reads too.
struct HoldsLog final {
    SessionEventLog log;
};
struct ReachesLog final {
    SessionEventLog& log;
};
struct HoldsWriter final {
    SessionEventWriter writer;
};
struct ReachesWriter final {
    SessionEventWriter& writer;
};
struct HoldsEvents final {
    Events events;
};
struct ReachesEvents final {
    Events& events;
};
static_assert(StoresNoBorrowOutside<HoldsLog> && StoresNoBorrowOutside<HoldsLog&>);
static_assert(StoresNoBorrowOutside<ReachesLog> && StoresNoBorrowOutside<HoldsWriter>);
static_assert(StoresNoBorrowOutside<HoldsEvents> && !StoresNoBorrowOutside<ReachesEvents>);
static_assert(!StoresNoBorrowOutside<ReachesWriter>);

// A log gives a const event and a prefix of its events, and a temporary log
// gives none.  No verb of a log gives its events away.  The appends of a writer
// do not throw.
template <class Log>
concept Reads = requires(Log&& log) {
    { static_cast<Log&&>(log)[std::size_t{0}] } noexcept -> std::same_as<SessionEvent const&>;
    { static_cast<Log&&>(log).back() } noexcept -> std::same_as<SessionEvent const&>;
    {
        static_cast<Log&&>(log).events()
    } noexcept -> std::same_as<::foundation::core::SegmentPrefix<SessionEvent const>>;
};
template <class Log>
concept Drains = requires(Log&& log) { static_cast<Log&&>(log).drain(); };
static_assert(Reads<SessionEventLog&> && Reads<SessionEventLog const&>);
static_assert(!Reads<SessionEventLog> && !Reads<SessionEventLog const>);
static_assert(!Drains<SessionEventLog> && !Drains<SessionEventLog&>);
static_assert(noexcept(std::declval<SessionEventWriter&>().record_now(std::declval<SessionEvent>()))
              && noexcept(std::declval<SessionEventWriter&>().record(std::declval<SessionEvent>())));
static_assert(sizeof(SessionEventWriter) == sizeof(SessionEventLog*),
              "the allocation capability of a writer must take no byte");

// A log is the lines of its two LiveLists, the events and the images, and one
// line for the count of the images, the session, the step counter and the
// claim of the writer.
static_assert(sizeof(SessionEventLog) == 13 * 64 && alignof(SessionEventLog) == 64);
static_assert(noexcept(std::declval<SessionEventWriter&>().record_now(
    std::declval<SessionEvent>(), std::declval<::foundation::core::View<std::byte const>>())));

// A body beside its caller can hold a reference to a log and read it, while the
// caller appends to it through the writer.  Two threads can hold a log that is
// not const too: each append needs the writer, and the claim of the mint keeps
// one.  No body can hold the writer of a log.
static_assert(::foundation::transfer::Shareable<SessionEventLog>
              && ::foundation::transfer::Synchronized<SessionEventLog>);
static_assert(::foundation::transfer::Sendable<SessionEventLog const&>
              && ::foundation::transfer::SendableBeside<SessionEventLog const&>
              && ::foundation::transfer::SendableBeside<SessionEventLog&>);
static_assert(!::foundation::transfer::Sendable<SessionEventWriter>
              && !::foundation::transfer::Sendable<SessionEventWriter&>);

// The row of SessionEventLog in the lend table of the base (the words of
// foundation/core/LendTable.h, and the table in its check file).
//   gives out                      operator[], back, events
//   doors that end, move or free   none (no drain, no move, no assignment)
//   mark                           owns_its_storage
//   step                           storage_stays
//   rule                           agrees
template <class Log>
concept GivesEventsOut = requires(Log const& log) {
    log[0];
    log.back();
    log.events();
};
static_assert(!::foundation::core::GivesBorrowOut<SessionEventLog> && GivesEventsOut<SessionEventLog>);
static_assert(::foundation::core::holds_row<SessionEventLog>(::foundation::core::LendClass::gives_out,
                                                             ::foundation::core::StorageMark::owns_its_storage,
                                                             ::foundation::core::LendStep::storage_stays,
                                                             ::foundation::core::LendRule::agrees));

// A call of a function with no body in the unit ends no borrow of a log, which
// states that it keeps its storage and which no code can move or assign.  The
// rule view-escape reads the body, and nothing calls it.
static_assert(::foundation::reflect::carries_annotation(^^SessionEventLog, ^^::foundation::core::owns_its_storage));
static_assert(!std::is_move_constructible_v<SessionEventLog> && !std::is_move_assignable_v<SessionEventLog>);
void record_out_of_line(SessionEventLog& log) noexcept;
[[nodiscard]] inline std::size_t read_across_a_call(SessionEventLog& log) noexcept {
    SessionEventLog::events_type const events = log.events();
    auto const first = events.get(0).expect("the log holds an event");
    record_out_of_line(log);
    return events.size() + first->step_id().raw();
}

// Only the allocation capability mints a writer.
template <class Marker, class Log>
concept MintsWriter = requires(Marker marker, Log&& log) {
    { mint_session_event_writer(marker, static_cast<Log&&>(log)) } noexcept -> std::same_as<SessionEventWriter>;
};
struct OtherTag final {};
static_assert(MintsWriter<::foundation::core::Alloc, SessionEventLog&>);
static_assert(!MintsWriter<OtherTag, SessionEventLog&> && !MintsWriter<::foundation::core::Alloc, SessionEventLog>);
static_assert(!MintsWriter<::foundation::core::Alloc, SessionEventLog const&>);

}  // namespace detail::event_log_checks

// The two byte routes read and write the types of the base: the record is
// a FixedArray, and the decoder reads a View of bytes.
static_assert(std::is_same_v<decltype(std::declval<SessionEvent const&>().encode()),
                             ::foundation::core::FixedArray<std::byte, session_event_size>>);
static_assert(std::is_invocable_v<decltype(&decode_session_event), ::foundation::core::View<std::byte const>>);

// The proof over each byte (foundation/core/Domain.h): the test that the decode
// of an event does for each control byte of the wire agrees with a walk of the
// enumerators.  The two read the enumerators by two routes: the test reads the
// sorted set of enum_from, and the walk is that of the names.
namespace detail::event_log_domain_checks {

template <class E>
[[nodiscard]] consteval bool walks_past(std::uint8_t byte) noexcept {
    bool is_found = false;
    ::foundation::core::for_each_enumerator_text<E>([&is_found, byte](E value, ::foundation::core::TextView) noexcept {
        if (static_cast<std::uint8_t>(value) == byte) is_found = true;
    });
    return is_found;
}

template <class E>
[[nodiscard]] consteval bool routes_agree(std::uint8_t byte) noexcept {
    return detail::event_log::names_enumerator<E>(byte) == walks_past<E>(byte);
}

inline constexpr auto names_each_byte = [](std::uint8_t byte) noexcept {
    return routes_agree<SessionOp>(byte) && routes_agree<StopReasonKind>(byte) && routes_agree<CheckpointChoice>(byte)
        && routes_agree<DetachReasonKind>(byte) && routes_agree<DeliveryFate>(byte)
        && routes_agree<CheckpointRole>(byte) && routes_agree<CipherTierTag>(byte) && routes_agree<CrashCause>(byte);
};
constexpr auto each_wire_byte = ::foundation::core::for_each_value<std::uint8_t, names_each_byte>();
static_assert(each_wire_byte.holds(), each_wire_byte.report());

}  // namespace detail::event_log_domain_checks

// A stored session event holds the values of these enums, and the decoder
// reads each byte that names an enumerator, so each value is a format.  A
// value pin holds each value and lets a rename pass.
namespace event_log_pins {
namespace fr = ::foundation::reflect;

static_assert(fr::pin_enum_values(::foundation::core::FixedArray<fr::enum_value_pin<SessionOp>, 22>{
    {SessionOp::Send, 1},
    {SessionOp::Recv, 2},
    {SessionOp::Select, 3},
    {SessionOp::Offer, 4},
    {SessionOp::Close, 5},
    {SessionOp::Detach, 6},
    {SessionOp::Stop, 7},
    {SessionOp::Checkpoint_Base, 8},
    {SessionOp::Checkpoint_Rollback, 9},
    {SessionOp::Delegate, 10},
    {SessionOp::Accept, 11},
    {SessionOp::StorePending, 12},
    {SessionOp::StoreCommitted, 13},
    {SessionOp::LoadFromTier, 14},
    {SessionOp::TierPromote, 15},
    {SessionOp::TierDemote, 16},
    {SessionOp::TierRestore, 17},
    {SessionOp::EpochedDelegate, 18},
    {SessionOp::EpochedAccept, 19},
    {SessionOp::CheckpointCommit, 20},
    {SessionOp::CheckpointRoll, 21},
    {SessionOp::CheckpointAbort, 22},
}));

static_assert(fr::pin_enum_values(::foundation::core::FixedArray<fr::enum_value_pin<StopReasonKind>, 4>{
    {StopReasonKind::Unknown, 0},
    {StopReasonKind::PeerCrashed, 1},
    {StopReasonKind::LocalAbort, 2},
    {StopReasonKind::Recovery, 3},
}));

static_assert(fr::pin_enum_values(::foundation::core::FixedArray<fr::enum_value_pin<CheckpointChoice>, 2>{
    {CheckpointChoice::Base, 1},
    {CheckpointChoice::Rollback, 2},
}));

static_assert(fr::pin_enum_values(::foundation::core::FixedArray<fr::enum_value_pin<DetachReasonKind>, 6>{
    {DetachReasonKind::Unknown, 0},
    {DetachReasonKind::InfiniteLoopProtocol, 1},
    {DetachReasonKind::TransportClosedOutOfBand, 2},
    {DetachReasonKind::TestInstrumentation, 3},
    {DetachReasonKind::AsyncCancellation, 4},
    {DetachReasonKind::OwnerLifetimeBoundEarlyExit, 5},
}));

static_assert(fr::pin_enum_values(::foundation::core::FixedArray<fr::enum_value_pin<DeliveryFate>, 2>{
    {DeliveryFate::Delivered, 0},
    {DeliveryFate::LostToCrashedPeer, 1},
}));

static_assert(fr::pin_enum_values(::foundation::core::FixedArray<fr::enum_value_pin<CheckpointRole>, 2>{
    {CheckpointRole::Active, 0},
    {CheckpointRole::Passive, 1},
}));

static_assert(fr::pin_enum_values(::foundation::core::FixedArray<fr::enum_value_pin<CrashCause>, 4>{
    {CrashCause::Abort, 0},
    {CrashCause::Throw, 1},
    {CrashCause::ErrorReturn, 2},
    {CrashCause::Unknown, 3},
}));

}  // namespace event_log_pins

}  // namespace fixy::session
