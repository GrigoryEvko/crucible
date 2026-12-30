#pragma once

// The resource handle of the OS doors: one descriptor of the kernel, with
// its kind and its rights in its type.
//
//   Handle<Kind, Rights>     owns one descriptor, and closes it at its end
//   HandleRef<Kind, Rights>  the borrow of the descriptor of a Handle
//   HandleInTransit<Kind, Rights, Part>
//                            a Handle, or a half of a stream socket, on its way
//                            to another thread: depart() of the owner gives it,
//                            and its arrive() gives the owner on the other
//                            thread
//   RightSet                 the rights of a handle: a set of named bits
//   kind::*                  the kinds of a handle: a closed list of tags
//   mint_duplicate<Fewer>(ctx, borrow)
//                            a second Handle of the open file of a borrow, with
//                            the rights Fewer
//
// Rights
//   RightSet is an enum class of named bits in 64 bits.  A class type that
//   is a template argument must have public members, so a class with a
//   private mask cannot be one, and an enum class is the strong type that
//   can.  No number converts to it.  The bits combine with |, and
//   HoldsRights<Held, Needed> is the subset test.  A door asks for the bits
//   of its call in its constraint, so a call through a handle that lacks a
//   right does not compile.  The low 32 bits are the rights of the calls,
//   and the high 32 bits are the families of the closed table of ioctls, one
//   bit for each family.
//
// Kinds
//   A kind is a tag of namespace kind, and the table of the kinds
//   (detail::kind_table) has one row for each of them, so a class of a caller
//   is no kind.  A socket kind takes the tag of its socket (fixy/os/Socket.h),
//   because the doors of a socket read its triple.
//
//   The row of a kind states the type of the file of its handle and the proof
//   of it (opened_type_of), and the constructor of a Handle takes an opened
//   number of that type.  So a Handle of the kind File is a regular file, and a
//   door of a file does no check of the type again.  A kind with no row is no
//   kind, and a Handle of it does not compile.
//
// Borrow
//   HandleRef is the one borrow of a descriptor.  It holds the number of the
//   descriptor and the generation of the number by value (the stamp of a
//   descriptor of fixy/os/Fd.h), and no address of its Handle.  Each Handle
//   advances the generation at its open, at its close and at its release to
//   an ABI, so a borrow that outlives its Handle, or whose Handle a move
//   assignment closed, is not current.  A door then gives ebadf and makes no
//   call on the number, which the kernel can have given to a later open.  A
//   move of a Handle on its thread keeps the generation, so a borrow taken
//   before the move stays current while the descriptor is open.  The borrow of
//   an empty Handle, such as one that a move emptied, holds -1.
//
//   The borrow states refers{} of foundation/Transfer.h over its kind, so the
//   rule view-escape refuses a return or a store of the borrow of a local
//   Handle, and the frame doors of the base read it as a borrow (HoldsNoBorrow
//   of foundation/core/Choice.h).  It states refers_by_number{}, and the
//   Handle states owns_by_number{}, so the rule also refuses a read of the
//   borrow after an assignment of its Handle, the end of its scope, or a door
//   that takes the Handle by an rvalue reference, such as depart().  A plain
//   move of the Handle keeps the borrow.  It also states thread_bound{} and
//   not_shareable{}: a door on a second thread can act on the number between
//   the check of the generation and the call, while the thread of the Handle
//   closes it, so the borrow stays on its thread.  A table that stores a
//   socket holds a ForeignSocketRef of fixy/os/Socket.h, which holds the same
//   stamp and is no borrow of a frame, and which stays on its thread too.  A
//   second thread that uses the open file holds a duplicate, or the Handle
//   itself through a transit.
//   restrict<Fewer>() gives a borrow with fewer rights, and no form gives
//   more rights.  A borrow of a temporary Handle does not compile.
//
// Transit
//   A Handle states thread_bound{} too, so no door of the base moves it to
//   another thread, and no object of static storage holds it.  Else the other
//   thread could close it while a door of the first thread is between the check
//   of a borrow and its call.  A move to another thread takes two steps.
//   depart() on the thread of the Handle advances the generation of the number
//   and gives a HandleInTransit, which holds the number.  arrive() on the other
//   thread gives the Handle.  Each borrow of the first thread is stale from
//   depart() on, so its door gives ebadf and makes no call.  No door of the
//   first thread is in a call at that time, because a borrow stays on its
//   thread.  A class that holds a Handle is thread-bound by its members, and it
//   needs a transit form of its own to move to another thread.
//
//   The part of a transit names the class of the owner that departs and
//   arrives: whole_handle for a Handle, and a part of fixy/os/Socket.h for a
//   half of a stream socket.  One template carries each of them.  A part is a
//   class of the base (TransitPart), so no class outside the base names an
//   owner that forges a transit of a number.  arrive() gives the number back
//   through from_transit_ of the owner, and the end of a transit that did not
//   arrive ends the number through end_number_ of the owner.  The two doors
//   take a TransitKey, which only a transit makes, so no other code calls them.
//   A transit carries the whole core of the owner, so an owner whose end acts
//   outside of its process keeps its process on the way (OwnedNumber).  Each
//   argument of a transit is a tag or a value, so the transfer walk reads it as
//   Sendable with no statement.
//
//   A transit is linear and owes a consume at its end, as a live fixy::Linear
//   does, so it ends in arrive().  The drop door and end_unrun_body of
//   foundation/Linear.h refuse it, so a body that holds one and whose thread did
//   not start runs through call_once on the calling thread.  The end of a
//   transit that did not arrive ends the number as its owner ends it, so no
//   descriptor leaks, and the rule must-consume reports such an end.  A transit
//   holds no borrow, so it is SendableOwned, and run_joined, run_beside and each
//   other door that reads the transfer walk take it.
//
// Duplicate
//   mint_duplicate gives a second number to the open file of a borrow, and a
//   Handle that owns the number (F_DUPFD_CLOEXEC).  Each of the two handles
//   closes its own number, and each number has its own generation, so a close
//   of one handle makes no borrow of the other one stale, and no door of one
//   handle can act on the number of the other.  The kernel counts the numbers
//   of the open file, and the file closes when the last of them closes.  So a
//   connection of a socket ends for its peer when the last handle of the socket
//   closes.  The rights of the duplicate are rights that the borrow holds.
//
//   A duplicate is the form of a second thread that uses the open file while
//   the first thread keeps its Handle.  A HandleRef and a ForeignSocketRef stay
//   on their thread, because a door of a second thread can act on the number
//   while the thread of the Handle closes it.  A second thread that uses the
//   open file holds a duplicate of its own, so no such time exists.
//
//   The mint can wait, because the growth of the table of the numbers of a
//   process with threads waits for each reader of the old table.
//
// Shared state
//   The two handles of a duplicate share the open file description of the
//   kernel, which holds the position of the file and the status flags (open(2)).
//   No door of the base changes the status flags of an open file.  read_full and
//   write_full of fixy/os/Fs.h read and move the position, so a duplicate of a
//   kind with a position holds no read, write or seek right (DuplicatesWith).
//   It can map the file, sync it, or look up paths beneath a directory.  An open
//   of the path gives a handle with a position of its own.
//
//   A perf event and a ring of io_uring give no duplicate.  A count of a perf
//   event is the difference of two reads, and a call of the right ioctl_perf of
//   the other handle can stop or reset the event between the two.  The queues of
//   a ring have one owner.
//
//   A socket shares its options, its queues and its shutdown state.  The kernel
//   orders each call of the two handles, and a read takes bytes that the other
//   handle does not get, so no call reads a state that another one left
//   half-changed.  Each door of fixy/os/Socket.h makes one call for one message.
//   Three doors of the base make more than one call for one run: read_full and
//   write_full of fixy/os/Fs.h, and zerocopy_transfer of fixy/os/Io.h.  A read of
//   the other handle between two calls takes bytes from the middle of the run,
//   and the run then holds bytes that do not follow each other in the stream.  A
//   write of the other handle puts its bytes into the middle of the run.
//
//   So the shape of a socket kind decides the rights of a duplicate.  The tag of
//   a socket kind of the base that states message_socket{} keeps one message for
//   each call, and a duplicate of it holds each right of its borrow.  Each other
//   socket kind is a stream, and a duplicate of it holds no read and no write
//   right: the borrow keeps each direction that it holds.  The statement counts
//   only on a tag of the base (is_class_of_the_base_ of
//   foundation/reflect/Members.h), because a wrong statement gives two readers
//   of one stream.  Two threads divide a stream socket by direction through
//   with_stream_halves of fixy/os/Socket.h, which gives a read half and a write
//   half of one socket.
//
// Doors
//   The constructor of a Handle from a descriptor is private.  Its friends
//   are the door classes that make the open, socket, perf_event_open, PTP
//   open, bpf and duplicate calls, and each door admits only its gated
//   mints.  The constructor takes an OpenedDescriptor of fixy/os/Fd.h, so
//   each number of a Handle has a generation and a file of the type of its
//   kind.  The doors
//   of the base read the descriptor of a borrow, and an owner reads the
//   descriptor of its own Handle, through detail::HandleDoor.  A use of a
//   namespace detail outside the base is a finding of the quarantine plugin.
//
// ABI descriptor
//   A call of a C ABI, such as a call of libbpf that takes a descriptor,
//   reads the raw descriptor of a borrow with abi_descriptor().  A C ABI that
//   takes the ownership of a descriptor gets it with release_to_abi(), which
//   empties the Handle.  A socket that a C library opened comes in through
//   admit_foreign_socket of fixy/os/Socket.h.  Each such call is inside an
//   opt-out region of the class ABI, or of the class PROBE for a test of raw
//   behavior, which states the reason.  No rule of the tree keeps these
//   members and admit_foreign_socket inside such a region, so a review of
//   each new use keeps that limit.  Each other caller uses a door of the base.

#include <fixy/os/Fd.h>
#include <foundation/ByteSeal.h>
#include <foundation/Linear.h>
#include <foundation/NoObject.h>
#include <foundation/Platform.h>
#include <foundation/Transfer.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Values.h>
#include <foundation/effects/Ctx.h>
#include <foundation/os/Errno.h>
#include <foundation/os/Fork.h>
#include <foundation/os/PathText.h>
#include <foundation/reflect/Annotation.h>
#include <foundation/reflect/Members.h>

#include <cstddef>
#include <cstdint>
#include <meta>
#include <type_traits>
#include <utility>

namespace fixy::fs {
class FileDoor;
}  // namespace fixy::fs

namespace fixy::net {
class SocketDoor;
}  // namespace fixy::net

namespace fixy::time {
class PtpDeviceDoor;
}  // namespace fixy::time

namespace fixy::perf {
class PerfEventDoor;
}  // namespace fixy::perf

namespace fixy::io {
class IoRingDoor;
}  // namespace fixy::io

namespace fixy::bpf {
class BpfDoor;
}  // namespace fixy::bpf

namespace fixy::os {

class DuplicateDoor;

// The rights of a handle.  Each named value is one bit, and none is the
// empty set.
enum class RightSet : std::uint64_t {
    none = 0,
    read = std::uint64_t{1} << 0U,
    write = std::uint64_t{1} << 1U,
    seek = std::uint64_t{1} << 2U,
    map = std::uint64_t{1} << 3U,
    map_exec = std::uint64_t{1} << 4U,
    sync = std::uint64_t{1} << 5U,
    lookup = std::uint64_t{1} << 6U,
    create = std::uint64_t{1} << 7U,
    remove = std::uint64_t{1} << 8U,
    transfer = std::uint64_t{1} << 9U,
    // io_uring_enter and io_uring_register on a ring of io_uring.
    ring_enter = std::uint64_t{1} << 10U,
    // A listing of the entries of a directory.  A listing reads a new open
    // of the directory and not the offset of the handle, so a duplicate of a
    // directory can hold the right.
    list = std::uint64_t{1} << 11U,
    // The attach of a BPF program to an event of the kernel, and a run of it
    // (fixy/os/Bpf.h).
    attach = std::uint64_t{1} << 12U,
    ioctl_ptp = std::uint64_t{1} << 32U,
    ioctl_socket = std::uint64_t{1} << 33U,
    ioctl_perf = std::uint64_t{1} << 34U,
};

// The union of two sets of rights.  The union is commutative, so the two
// arguments can swap with no change of meaning.
[[nodiscard]] constexpr RightSet operator|(RightSet left, RightSet right) noexcept {
    return static_cast<RightSet>(std::to_underlying(left) | std::to_underlying(right));
}

// True when the set Held holds each right of the set Needed.
template <RightSet Held, RightSet Needed>
concept HoldsRights = (std::to_underlying(Held) & std::to_underlying(Needed)) == std::to_underlying(Needed);

// The rights of the set Held with no right of the set Removed.
template <RightSet Held, RightSet Removed>
inline constexpr RightSet rights_without =
    static_cast<RightSet>(std::to_underlying(Held) & ~std::to_underlying(Removed));

// The annotation of the tag of a socket kind that keeps one message for each
// call, such as a raw or a datagram socket (the shape of a socket kind).  A
// tag of the base with no statement is a stream.
struct message_socket final {};

// The kinds of a handle.
namespace kind {
// A regular file of a file system.
struct File final {};
// A character device of a device node, such as /dev/null.  No door maps it.
struct CharacterDevice final {};
// A directory, the root of the paths beneath it.
struct Directory final {};
// A socket of the kind SocketKind of fixy/os/Socket.h.
template <class SocketKind>
struct Socket final {};
// An event or a counter of perf_event_open.
struct PerfEvent final {};
// A ring of io_uring.
struct IoRing final {};
// A PTP hardware clock of a /dev/ptpN node.
struct PtpClock final {};
// A memory file whose size never decreases (mint_sealed_memory of
// fixy/os/Fs.h).
struct SealedMemory final {};
// A regular file with fs-verity, whose bytes and size never change
// (mint_verity_file_at of fixy/os/Fs.h).
struct VerityFile final {};
// A memory file with the seals of each write and each change of its size,
// whose bytes and size never change (mint_immutable_memory of fixy/os/Fs.h).
struct ImmutableMemory final {};
// A BPF map whose keys are of the type Key and whose values are of the type
// Value (fixy/os/Bpf.h).  A map of the key and the value UntypedEntry holds
// bytes of the sizes of its make.
template <class Key, class Value>
struct BpfMap final {};
// A loaded BPF program.
struct BpfProgram final {};
// The attach of a BPF program to an event: the program runs at each event
// while the link is open.
struct BpfLink final {};
// The type records of a BPF object, which the kernel checks at the load (BTF).
struct BpfTypeInfo final {};
}  // namespace kind

namespace detail {

// The state of an open file that two numbers of it share (the shared state).
enum class SharedState : std::uint8_t {
    // A state with one owner: the count and the enable of a perf event, and the
    // queues of a ring of io_uring.
    owned,
    // The position of the file, which read_full and write_full of fixy/os/Fs.h
    // read and move.
    position,
    // The options, the queues and the shutdown state of a socket.
    socket,
    // None: each call of the base on a PTP clock reads the device, and it keeps
    // no state in the open file.
    none,
};

// The answer of a kind to a write whose reader is gone (the pipe signal of
// foundation/os/PipeSignal.h).
enum class PipeSignal : std::uint8_t {
    // The write can raise SIGPIPE, so a door of a write blocks the signal for
    // its call: a socket, and each kind whose row states no answer.
    can_raise,
    // The write of the kind raises no SIGPIPE, so a door of a write makes the
    // write alone: a regular file, a device, sealed memory, a perf event and a
    // ring of io_uring.  No kind of the base is a pipe.
    raises_none,
};

// One row of the table of the kinds: a kind, or the template of a family of
// kinds, the type of the opened number of its handles (the opened descriptor
// of fixy/os/Fd.h), the state that a duplicate shares, and the answer of a
// write whose reader is gone.  A row that states no shared state gives no
// duplicate.  A row that states no answer of a write can raise SIGPIPE, so a
// new kind keeps the block of the signal until its row states otherwise.
struct KindRow final {
    std::meta::info kind{};
    ::fixy::fs::OpenedType type{};
    SharedState shared = SharedState::owned;
    PipeSignal pipe_signal = PipeSignal::can_raise;
};

// The table of the kinds.  A node of /dev/ptpN can be another device, and the
// kernel refuses each PTP call on one, so the row of a PTP clock states the
// device and no more.
inline constexpr KindRow kind_table[] = {
    {^^kind::File, ::fixy::fs::OpenedType::regular_file, SharedState::position, PipeSignal::raises_none},
    {^^kind::CharacterDevice, ::fixy::fs::OpenedType::character_device, SharedState::position, PipeSignal::raises_none},
    {^^kind::PtpClock, ::fixy::fs::OpenedType::character_device, SharedState::none, PipeSignal::raises_none},
    {^^kind::Directory, ::fixy::fs::OpenedType::of_call, SharedState::position, PipeSignal::raises_none},
    {^^kind::Socket, ::fixy::fs::OpenedType::of_call, SharedState::socket, PipeSignal::can_raise},
    {^^kind::PerfEvent, ::fixy::fs::OpenedType::of_call, SharedState::owned, PipeSignal::raises_none},
    {^^kind::IoRing, ::fixy::fs::OpenedType::of_call, SharedState::owned, PipeSignal::raises_none},
    {^^kind::SealedMemory, ::fixy::fs::OpenedType::of_call, SharedState::position, PipeSignal::raises_none},
    {^^kind::VerityFile, ::fixy::fs::OpenedType::verity_file, SharedState::position, PipeSignal::raises_none},
    {^^kind::ImmutableMemory, ::fixy::fs::OpenedType::of_call, SharedState::position, PipeSignal::raises_none},
    {^^kind::BpfMap, ::fixy::fs::OpenedType::of_call, SharedState::owned, PipeSignal::raises_none},
    {^^kind::BpfProgram, ::fixy::fs::OpenedType::of_call, SharedState::owned, PipeSignal::raises_none},
    {^^kind::BpfLink, ::fixy::fs::OpenedType::of_call, SharedState::owned, PipeSignal::raises_none},
    {^^kind::BpfTypeInfo, ::fixy::fs::OpenedType::of_call, SharedState::owned, PipeSignal::raises_none},
};
inline constexpr std::size_t kind_count = sizeof kind_table / sizeof kind_table[0];

// The index of the row of kind, or kind_count when the table has none.  A
// specialization of a template has the row of its template.  Complexity:
// linear in the rows, at compile time.
[[nodiscard]] consteval std::size_t kind_row_of_(std::meta::info kind) noexcept {
    std::meta::info const bare = std::meta::dealias(kind);
    std::meta::info const wanted = std::meta::has_template_arguments(bare) ? std::meta::template_of(bare) : bare;
    for (std::size_t row = 0; row < kind_count; ++row) {
        if (kind_table[row].kind == wanted) return row;
    }
    return kind_count;
}

// The answer of kind to a write whose reader is gone, from its row.  A function
// of a reflection and not a template, because a caller can specialize a
// template for one kind.
[[nodiscard]] consteval PipeSignal pipe_signal_of_(std::meta::info kind) noexcept {
    return kind_table[kind_row_of_(kind)].pipe_signal;
}

// The type of the opened number of a handle of kind, from its row.  A function of
// a reflection for the same reason, so a gate can read it.
[[nodiscard]] consteval ::fixy::fs::OpenedType opened_type_at_(std::meta::info kind) noexcept {
    return kind_table[kind_row_of_(kind)].type;
}

}  // namespace detail

// A kind of namespace kind: a class with a row in the table of the kinds, so a
// class of a different header is no kind.
template <class Kind>
concept HandleKind = detail::kind_row_of_(^^Kind) < detail::kind_count;

// The type of the opened number of a handle of the kind Kind.
template <class Kind>
    requires HandleKind<Kind>
[[nodiscard]] consteval ::fixy::fs::OpenedType opened_type_of() noexcept {
    return detail::opened_type_at_(^^Kind);
}

namespace detail {

// True when the kind is a socket whose tag is a class of the base and states
// message_socket{} (the shape of a socket kind).  Each other socket kind is a
// stream.  Complexity: the depth of the scopes of the tag, at compile time.
[[nodiscard]] consteval bool is_message_socket_(std::meta::info kind) {
    std::meta::info const bare = std::meta::dealias(kind);
    if (!std::meta::has_template_arguments(bare) || std::meta::template_of(bare) != ^^kind::Socket) return false;
    std::meta::info const tag = ::foundation::core::detail::template_argument_at(bare, 0);
    return ::foundation::reflect::is_class_of_the_base_(tag)
        && ::foundation::reflect::carries_annotation(tag, ^^message_socket);
}

// True when a duplicate of a handle of the kind can hold the rights fewer (the
// shared state).  A state with no arm gives no duplicate.  A stream socket
// gives a duplicate with no direction, and a message socket a duplicate with
// each right (the shape of a socket kind).
[[nodiscard]] consteval bool duplicates_with_(std::meta::info kind, RightSet fewer) {
    switch (kind_table[kind_row_of_(kind)].shared) {
        case SharedState::none:
            return true;
        case SharedState::socket:
            return is_message_socket_(kind)
                || (std::to_underlying(fewer) & std::to_underlying(RightSet::read | RightSet::write)) == 0;
        case SharedState::position:
            return (std::to_underlying(fewer) & std::to_underlying(RightSet::read | RightSet::write | RightSet::seek))
                == 0;
        case SharedState::owned:
        default:
            return false;
    }
}

}  // namespace detail

// A duplicate of a handle of the kind Kind can hold the rights Fewer (the shared
// state).  A kind whose open file has a position gives no duplicate that reads,
// writes or seeks, so no two handles move one position.  A stream socket gives
// no duplicate that reads or writes, so no two handles hold one direction.
template <class Kind, RightSet Fewer>
concept DuplicatesWith = HandleKind<Kind> && detail::duplicates_with_(^^Kind, Fewer);

// A socket kind whose tag states no message shape (the shape of a socket kind).
template <class Kind>
concept StreamSocketKind =
    HandleKind<Kind> && std::meta::has_template_arguments(std::meta::dealias(^^Kind))
    && std::meta::template_of(std::meta::dealias(^^Kind)) == ^^kind::Socket && !detail::is_message_socket_(^^Kind);

template <class Kind, RightSet Rights>
    requires HandleKind<Kind>
class Handle;

template <class Kind, RightSet Rights>
    requires HandleKind<Kind>
class HandleRef;

// The part of a transit that carries a whole Handle (the transit).  A part
// names the class of the owner that departs and arrives.  The parts of the two
// halves of a stream socket are in fixy/os/Socket.h.
struct whole_handle final {
    template <class Kind, RightSet Rights>
    using owner = Handle<Kind, Rights>;
};

// A part of a transit: a class of the base that names the class of its owner.
// A part of a class outside the base could name an owner that forges a
// transit of a number that a Handle owns, so the gate trusts only the base.
template <class Part, class Kind, RightSet Rights>
concept TransitPart =
    ::foundation::reflect::is_class_of_the_base_(^^Part) && requires { typename Part::template owner<Kind, Rights>; };

template <class Kind, RightSet Rights, class Part = whole_handle>
    requires HandleKind<Kind> && TransitPart<Part, Kind, Rights>
class HandleInTransit;

// The key of a transit (the transit).  Only a transit makes one, and no code
// copies or moves it.  An owner takes its number back and ends a number that
// did not arrive only through a door that takes the key, so the owner need not
// befriend the transit, and an owner of another header can depart.
class TransitKey final {
    // No start of a lifetime over bytes builds a key (foundation/ByteSeal.h).
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};

    constexpr TransitKey() noexcept = default;

    template <class Kind, RightSet Rights, class Part>
        requires HandleKind<Kind> && TransitPart<Part, Kind, Rights>
    friend class HandleInTransit;

public:
    TransitKey(TransitKey const&) = delete("a key of a transit stays in the call of the transit that made it");
    TransitKey&
    operator=(TransitKey const&) = delete("a key of a transit stays in the call of the transit that made it");
};

namespace detail {

// The door of the calls of the base to the descriptor of a borrow.  No
// object of it exists.  descriptor_of gives the descriptor of a current
// borrow, or -1 for an empty or a stale borrow, so the door of the call gives
// ebadf and makes no system call.  owned_descriptor_of gives the descriptor
// of a Handle to its owner, which keeps the Handle alive, so it reads no
// generation.  stamp_of gives the stamp of a borrow, for a ForeignSocketRef
// of the same socket.  borrow_of_owned_number gives the borrow of a number
// that an owner of the base other than a Handle holds, such as a half of a
// stream socket of fixy/os/Socket.h.
struct HandleDoor final : ::foundation::NoObject<HandleDoor> {
    template <class Kind, RightSet Rights>
    [[nodiscard]] static int descriptor_of(HandleRef<Kind, Rights> borrow) noexcept;

    // The open number of a current borrow, or ebadf for an empty or a stale
    // borrow (the open number of foundation/os/Errno.h).  Each door of a call
    // reads its borrow here one time, and its floor door takes the number.
    template <class Kind, RightSet Rights>
    [[nodiscard]] static ::foundation::core::Result<::foundation::os::OpenNumber, ::foundation::os::Errno>
    number_of(HandleRef<Kind, Rights> borrow) noexcept;

    template <class Kind, RightSet Rights>
    [[nodiscard]] static int owned_descriptor_of(Handle<Kind, Rights> const& owner) noexcept;

    // Empties owner, whose number a child closed in its fork.  The call closes
    // nothing and advances no generation, because the number can belong to a later
    // open of the child.
    template <class Kind, RightSet Rights>
    static void forget_closed_number(Handle<Kind, Rights>& owner) noexcept;

    template <class Kind, RightSet Rights>
    [[nodiscard]] static ::fixy::fs::DescriptorStamp stamp_of(HandleRef<Kind, Rights> borrow) noexcept;

    template <class Kind, RightSet Rights>
    [[nodiscard]] static HandleRef<Kind, Rights> borrow_of_owned_number(int descriptor) noexcept;
};

// The number of a descriptor that one owner of the base holds: a Handle, a
// half of a stream socket of fixy/os/Socket.h, or a transit.  End is a private
// class of the owner, whose static member end_ ends a number: a close, or a
// shutdown and a close.  No code outside the owner names End, so no code
// outside it builds a core that ends a number of its choice.  A move takes
// the number, and the source holds -1.  The end of the core ends its number.
//
// The end_ of an End that ActsOutside changes the open file of the number, which a child of
// a fork shares with its parent, and close_alone_ of it closes the number alone.  The core
// then keeps the process in which it began (OwnerProcess of foundation/os/Fork.h), and in a
// child of a fork it closes the number alone.  The process follows the number through each
// move and through a transit, so a copy in a child never becomes the owner of the child.
template <class End>
concept ActsOutside = requires(int number) {
    { End::close_alone_(number) } noexcept;
};

// The part of a core whose end acts on its process alone.
struct NoOwnerProcess final {};

template <class End>
class [[nodiscard]] OwnedNumber final {
    using Process = std::conditional_t<ActsOutside<End>, ::foundation::os::OwnerProcess, NoOwnerProcess>;

    int number_ = -1;
    [[no_unique_address]] Process process_{};

    template <class Other>
    friend class OwnedNumber;

public:
    // The empty core holds no number and ends nothing.
    constexpr OwnedNumber() noexcept = default;

    // The core of number, which the owner holds from then on.
    constexpr OwnedNumber(End, int number) noexcept
        requires(!ActsOutside<End>)
        : number_{number} {}

    // The core of number, whose owner began in process.
    constexpr OwnedNumber(End, int number, ::foundation::os::OwnerProcess process) noexcept
        requires ActsOutside<End>
        : number_{number}, process_{process} {}

    // Takes the number of a core that ends it in another way, with its process (the transit).
    // The two ends act outside, or neither one does, so no such step loses the process.
    template <class Other>
        requires(ActsOutside<End> == ActsOutside<Other>)
    constexpr OwnedNumber(End, OwnedNumber<Other>&& other) noexcept
        : number_{::foundation::core::exchange(other.number_, -1)}, process_{other.process_} {}

    OwnedNumber(OwnedNumber const&) = delete("a number has one owner: a copy would end it two times");
    OwnedNumber& operator=(OwnedNumber const&) = delete("a number has one owner: a copy would end it two times");

    constexpr OwnedNumber(OwnedNumber&& other) noexcept
        : number_{::foundation::core::exchange(other.number_, -1)}, process_{other.process_} {}

    // Ends the number of this core, and takes the number of other.
    OwnedNumber& operator=(OwnedNumber&& other) noexcept {
        if (this != &other) {
            end();
            number_ = ::foundation::core::exchange(other.number_, -1);
            process_ = other.process_;
        }
        return *this;
    }

    ~OwnedNumber() noexcept { end(); }

    // The number, or -1 for the empty core.
    [[nodiscard]] constexpr int number() const noexcept { return number_; }

    // Gives the number to the caller, which ends it from then on, and leaves
    // the core empty.
    [[nodiscard]] constexpr int release() noexcept { return ::foundation::core::exchange(number_, -1); }

    // Ends the number now, and leaves the core empty.
    void end() noexcept {
        if (number_ < 0) return;
        int const number = ::foundation::core::exchange(number_, -1);
        if constexpr (ActsOutside<End>) {
            if (!process_.is_caller()) [[unlikely]] {
                End::close_alone_(number);
                return;
            }
        }
        End::end_(number);
    }
};

}  // namespace detail

template <class Kind, RightSet Rights>
    requires HandleKind<Kind>
class [[nodiscard]][[= ::foundation::transfer::refers{^^Kind}]][[= ::foundation::transfer::refers_by_number{}]]
                   [[= ::foundation::transfer::thread_bound{}]][[= ::foundation::transfer::not_shareable{}]]
    HandleRef final {
    // The number of the descriptor of the Handle and its generation, or the
    // empty stamp for the borrow of an empty Handle.  The stamp holds the
    // seal of foundation/ByteSeal.h, so no copy of bytes builds a borrow.
    ::fixy::fs::DescriptorStamp stamp_{};

    explicit constexpr HandleRef(::fixy::fs::DescriptorStamp stamp) noexcept : stamp_{stamp} {}

    template <class OtherKind, RightSet OtherRights>
        requires HandleKind<OtherKind>
    friend class Handle;

    template <class OtherKind, RightSet OtherRights>
        requires HandleKind<OtherKind>
    friend class HandleRef;

    friend struct detail::HandleDoor;

public:
    using kind_type = Kind;
    static constexpr RightSet rights = Rights;

    // A borrow with the rights Fewer, which this borrow holds.  It keeps the
    // stamp of this borrow.
    template <RightSet Fewer>
        requires HoldsRights<Rights, Fewer>
    [[nodiscard]] constexpr HandleRef<Kind, Fewer> restrict() const noexcept {
        return HandleRef<Kind, Fewer>{stamp_};
    }

    // True when the Handle still owns the descriptor of the borrow.  False
    // for the borrow of an empty Handle, and for a borrow whose Handle closed
    // or released the descriptor since the borrow.  Complexity: one acquire
    // load.
    [[nodiscard]] bool is_open() const noexcept { return stamp_.is_current(); }

    // The raw descriptor, for a call of a C ABI only (the ABI descriptor).
    // The descriptor of the borrow of an empty Handle, and of a borrow that
    // is not open, is -1, so a C ABI gets no number of a later open.  A
    // constant evaluation reads no generation and gives the number.
    [[nodiscard]] constexpr int abi_descriptor() const noexcept {
        if consteval {
            return stamp_.number();
        }
        return stamp_.current_number();
    }
};

template <class Kind, RightSet Rights>
[[nodiscard]] int detail::HandleDoor::descriptor_of(HandleRef<Kind, Rights> borrow) noexcept {
    return borrow.stamp_.current_number();
}

template <class Kind, RightSet Rights>
[[nodiscard]] ::foundation::core::Result<::foundation::os::OpenNumber, ::foundation::os::Errno>
detail::HandleDoor::number_of(HandleRef<Kind, Rights> borrow) noexcept {
    return ::foundation::os::OpenNumber::admit(borrow.stamp_.current_number());
}

template <class Kind, RightSet Rights>
[[nodiscard]] ::fixy::fs::DescriptorStamp detail::HandleDoor::stamp_of(HandleRef<Kind, Rights> borrow) noexcept {
    return borrow.stamp_;
}

template <class Kind, RightSet Rights>
[[nodiscard]] HandleRef<Kind, Rights> detail::HandleDoor::borrow_of_owned_number(int descriptor) noexcept {
    return HandleRef<Kind, Rights>{::fixy::fs::DescriptorStamp::read_now(descriptor)};
}

// Appends the number of the descriptor of borrow to path, in decimal, for a
// path under /proc/self/fd or /dev/fd that names the open file of the
// descriptor.  A borrow that is not open gives ebadf, and a number that does
// not fit gives enametoolong.  Each error leaves the path as it was.
template <class Kind, RightSet Rights, std::size_t Capacity>
[[nodiscard]] ::foundation::core::Result<::foundation::core::Unit, ::foundation::os::Errno>
append_descriptor_number(::foundation::os::PathText<Capacity>& path, HandleRef<Kind, Rights> borrow) noexcept {
    CRUCIBLE_TRY(number, detail::HandleDoor::number_of(borrow));
    return path.append_decimal(static_cast<std::uint64_t>(number.raw()));
}

// Exclusive ownership of one descriptor of the kind Kind with the rights
// Rights, closed at the end of the Handle.  The Handle stays on its thread
// (thread_bound{}), and depart() moves it to another thread (the transit).
// The Handle owns the descriptor by its number (owns_by_number{}), so the
// quarantine plugin ends each HandleRef of it at its end and at each door
// that takes it by an rvalue reference.
template <class Kind, RightSet Rights>
    requires HandleKind<Kind>
class [[nodiscard]][[= ::foundation::transfer::thread_bound{}]][[= ::foundation::transfer::owns_by_number{}]]
    Handle final {
    // The end of a number of a Handle: the close.  The generation advances
    // before the close (close_owned_descriptor_ of fixy/os/Fd.h), so no open
    // of another thread takes the number first.
    struct Close final {
        static void end_(int descriptor) noexcept { ::fixy::fs::detail::close_owned_descriptor_(descriptor); }
    };

    detail::OwnedNumber<Close> descriptor_{};

    // The open gave the number to this Handle, so the generation of the
    // number advances (the generation of a descriptor of fixy/os/Fd.h).  The
    // number is below the slots of the generations, and its file has the type
    // of the kind (the opened descriptor of fixy/os/Fd.h).
    explicit Handle(::fixy::fs::OpenedDescriptor<opened_type_of<Kind>()>&& opened) noexcept
        : descriptor_{Close{}, std::move(opened).take()} {
        ::fixy::fs::detail::advance_descriptor_generation_(descriptor_.number());
    }

    friend class ::fixy::fs::FileDoor;
    friend class ::fixy::net::SocketDoor;
    friend class ::fixy::time::PtpDeviceDoor;
    friend class ::fixy::perf::PerfEventDoor;
    friend class ::fixy::io::IoRingDoor;
    friend class ::fixy::bpf::BpfDoor;
    friend class DuplicateDoor;
    friend struct detail::HandleDoor;

public:
    using kind_type = Kind;
    static constexpr RightSet rights = Rights;

    // The empty handle owns nothing and closes nothing, so it stays public:
    // it claims no descriptor.
    Handle() noexcept = default;

    Handle(Handle const&) = delete("a descriptor has one owner: a copy would close it two times");
    Handle& operator=(Handle const&) = delete("a descriptor has one owner: a copy would close it two times");

    // A move takes the descriptor, and the source holds none.  The move
    // assignment closes the descriptor that it replaces.
    Handle(Handle&&) noexcept = default;
    Handle& operator=(Handle&&) noexcept = default;
    ~Handle() = default;

    [[nodiscard]] bool is_open() const noexcept { return descriptor_.number() >= 0; }

    // The borrow of the descriptor with each right of this Handle.  The
    // borrow holds the stamp of the descriptor now, so it fails closed when
    // this Handle closes or releases the descriptor.  The borrow of an empty
    // Handle holds the empty stamp.  Complexity: one acquire load.
    [[nodiscard]] HandleRef<Kind, Rights> ref() const& noexcept {
        return HandleRef<Kind, Rights>{::fixy::fs::DescriptorStamp::read_now(descriptor_.number())};
    }
    void ref() const&& = delete("the borrow of a temporary handle dangles at the end of the full expression");

    // Gives the descriptor to the caller, which closes it from then on, and
    // leaves this Handle empty (the ABI descriptor).  The one caller is a C
    // ABI that takes the ownership of a descriptor, such as a link of libbpf,
    // inside an opt-out region of the class ABI.  An empty Handle gives -1.
    // The base gives up the number, so its generation advances, and no
    // ForeignSocketRef of the number is current after the release.
    [[nodiscard]] int release_to_abi() && noexcept {
        ::fixy::fs::detail::advance_descriptor_generation_(descriptor_.number());
        return descriptor_.release();
    }

    // Gives the descriptor to a transit for another thread, and leaves this
    // Handle empty (the transit).  The generation of the number advances
    // first, on this thread, so each borrow and each ForeignSocketRef of the
    // number is stale from then on.  A door that reads such a borrow after the
    // departure gives ebadf at run time and makes no call.  The quarantine
    // plugin also refuses a read of a HandleRef after the departure at compile
    // time.  An empty Handle gives an empty transit.  Complexity: one atomic
    // step.
    [[nodiscard]] HandleInTransit<Kind, Rights> depart() && noexcept {
        ::fixy::fs::detail::advance_descriptor_generation_(descriptor_.number());
        return HandleInTransit<Kind, Rights>{std::move(descriptor_)};
    }

    // The Handle of a number that a transit carried (the transit).  The
    // generation of the number stays.  Only a transit has the key.
    template <class InTransit>
    [[nodiscard]] static Handle from_transit_(TransitKey, detail::OwnedNumber<InTransit>&& number) noexcept {
        Handle handle{};
        handle.descriptor_ = detail::OwnedNumber<Close>{Close{}, std::move(number)};
        return handle;
    }

    // The end of a number that a transit carried and that did not arrive: the
    // close of the descriptor.  Only a transit has the key.
    static void end_number_(TransitKey, int descriptor) noexcept {
        if (descriptor >= 0) Close::end_(descriptor);
    }

private:
    // The Handle of a number that the base owns already, for the join of the
    // halves of a stream socket (fixy/os/Socket.h).  The generation of the
    // number stays.
    [[nodiscard]] static Handle adopt_number_(int descriptor) noexcept {
        Handle handle{};
        handle.descriptor_ = detail::OwnedNumber<Close>{Close{}, descriptor};
        return handle;
    }
};

template <class Kind, RightSet Rights>
[[nodiscard]] int detail::HandleDoor::owned_descriptor_of(Handle<Kind, Rights> const& owner) noexcept {
    return owner.descriptor_.number();
}

template <class Kind, RightSet Rights>
void detail::HandleDoor::forget_closed_number(Handle<Kind, Rights>& owner) noexcept {
    static_cast<void>(owner.descriptor_.release());
}

// A Handle, or a half of a stream socket, on its way to another thread (the
// transit): the number of its descriptor, which depart() of the owner made
// stale for each borrow of the sending thread.  The part names the class of
// the owner.  Its one consumer is arrive().
template <class Kind, RightSet Rights, class Part>
    requires HandleKind<Kind> && TransitPart<Part, Kind, Rights>
class [[nodiscard]][[= ::foundation::linear::linear{}]][[= ::foundation::linear::owes_consume{}]]
    HandleInTransit final {
    // The class of the owner that departs and arrives.
    using owner_type = typename Part::template owner<Kind, Rights>;

    // The end of a transit that did not arrive ends the number as the owner
    // ends it, so no descriptor leaks: a Handle and a read half close it, and
    // a write half shuts down its direction first.  The rule must-consume
    // reports such an end.
    // A part that states ends_outside has an owner whose end acts outside (ActsOutside).
    struct EndAsTheOwner final {
        static void end_(int descriptor) noexcept { owner_type::end_number_(TransitKey{}, descriptor); }
        static void close_alone_(int descriptor) noexcept
            requires requires { requires Part::ends_outside; }
        {
            ::fixy::fs::detail::close_owned_descriptor_(descriptor);
        }
    };

    // The number of the descriptor, or -1 for the transit of an empty Handle
    // and for a transit that a move emptied.
    detail::OwnedNumber<EndAsTheOwner> descriptor_{};
    // No start of a lifetime over bytes builds a transit
    // (foundation/ByteSeal.h).
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};

    // The one door is depart() of the owner, which gives its whole core.
    template <class Held>
    [[nodiscard]] explicit HandleInTransit(detail::OwnedNumber<Held>&& number) noexcept
        : descriptor_{EndAsTheOwner{}, std::move(number)} {}

    friend owner_type;

public:
    using kind_type = Kind;
    using part_type = Part;
    static constexpr RightSet rights = Rights;

    HandleInTransit(HandleInTransit const&) =
        delete("a transit carries one descriptor: a copy would give it to two Handles");
    HandleInTransit&
    operator=(HandleInTransit const&) = delete("a transit carries one descriptor: a copy would give it to two Handles");

    // A move takes the descriptor, and the source holds none.
    [[nodiscard]] HandleInTransit(HandleInTransit&&) noexcept = default;
    HandleInTransit& operator=(HandleInTransit&&) =
        delete("a transit ends in its arrive: an assignment would end the transit that it replaces");
    ~HandleInTransit() = default;

    // The owner of the descriptor, on the calling thread.  It keeps the
    // generation that depart() gave: the transit gives no borrow, so no stamp
    // of that generation exists before this call.  The transit of an empty
    // Handle gives an empty Handle.
    [[nodiscard]] owner_type arrive() && noexcept {
        return owner_type::from_transit_(TransitKey{}, std::move(descriptor_));
    }
};

// The gate of a duplicate: the context admits the duplicate call (fcntl), which
// can wait, the borrow holds the rights Fewer, and the kind gives a duplicate
// with them.
template <typename Ctx, class Kind, RightSet Held, RightSet Fewer>
concept CtxFitsDuplicate = ::fixy::fs::CtxFitsFileCall<Ctx, ::fixy::atom::syscall::SyscallId::fcntl>
                        && HoldsRights<Held, Fewer> && DuplicatesWith<Kind, Fewer>;

// Declared here and defined below DuplicateDoor, because DuplicateDoor names it
// as its friend, and a friend must already have been declared.
template <RightSet Fewer, class Kind, RightSet Rights, ::foundation::effects::IsCtx Ctx>
    requires CtxFitsDuplicate<Ctx, Kind, Rights, Fewer>
[[nodiscard]] inline ::foundation::core::Result<Handle<Kind, Fewer>, ::foundation::os::Errno>
mint_duplicate(Ctx const&, HandleRef<Kind, Rights> borrow) noexcept;

// The door to the duplicate of a number.  No object of it exists.  Its member
// is private, and its one friend is mint_duplicate.  A Handle befriends this
// class, so a duplicate comes only from that mint, after its gate.  The two
// numbers have one open file, whose type the Handle of the first one states.
class DuplicateDoor final : ::foundation::NoObject<DuplicateDoor> {
    template <RightSet FriendFewer, class FriendKind, RightSet FriendRights, ::foundation::effects::IsCtx FriendCtx>
        requires CtxFitsDuplicate<FriendCtx, FriendKind, FriendRights, FriendFewer>
    friend auto mint_duplicate(FriendCtx const&, HandleRef<FriendKind, FriendRights>) noexcept
        -> ::foundation::core::Result<Handle<FriendKind, FriendFewer>, ::foundation::os::Errno>;

    template <class Kind, RightSet Fewer>
    [[nodiscard]] static ::foundation::core::Result<Handle<Kind, Fewer>, ::foundation::os::Errno>
    own_(::fixy::fs::DuplicateKey key, ::foundation::os::OpenNumber descriptor) noexcept {
        constexpr ::fixy::fs::OpenedType type = opened_type_of<Kind>();
        return ::fixy::fs::detail::OpenedDescriptorDoor::admit_duplicate<type>(
            ::fixy::fs::detail::duplicate_descriptor_(key, descriptor.raw()),
            [](::fixy::fs::OpenedDescriptor<type> opened) noexcept { return Handle<Kind, Fewer>{std::move(opened)}; });
    }
};

// A Handle with the rights Fewer of the open file of borrow (the duplicate).  A
// borrow that is not open gives ebadf, and a process with no free number gives
// emfile.
template <RightSet Fewer, class Kind, RightSet Rights, ::foundation::effects::IsCtx Ctx>
    requires CtxFitsDuplicate<Ctx, Kind, Rights, Fewer>
[[nodiscard]] inline ::foundation::core::Result<Handle<Kind, Fewer>, ::foundation::os::Errno>
mint_duplicate(Ctx const& ctx, HandleRef<Kind, Rights> borrow) noexcept {
    CRUCIBLE_TRY(number, detail::HandleDoor::number_of(borrow));
    return DuplicateDoor::own_<Kind, Fewer>(::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::fcntl>(ctx),
                                            number);
}

}  // namespace fixy::os
