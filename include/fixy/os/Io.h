#pragma once

// The io_uring ring and the zero-copy transfers.
//
// An atom pack says which engine, how many submission and completion
// entries, which setup flags, or which zero-copy primitive, and the pack
// is read twice: once for the IORING_SETUP_* word the syscall takes, and
// once for the effect row the calling context has to admit.
//
// Design notes:
//
//  1. The atoms fixy::atom::io::{engine, zerocopy, ring_flag,
//     sq_entries, cq_entries} carry the axis and the row.  The context
//     gate reads the row off the pack and does not name IO and Block by
//     hand.  A check in the check file of this header pins the derived
//     row to IO and Block.
//
//  2. Only engine::IoUring reaches a mint, and only zerocopy::Sendfile
//     and zerocopy::CopyFileRange reach a transfer.  The predicates that
//     refuse a tag are concepts over closed lists: EngineIsIoUring and
//     SimpleTransfer answer false for every tag that they do not name, so
//     a tag added to either namespace later is refused on the day it
//     appears rather than on the day somebody remembers to extend a gate.
//
//     A pack that names no ring-flag atom sets up a ring with no setup
//     bits, so no tag stands for the default ring.
//
//  3. IoUringRing's constructor is private, its sole friend is IoRingDoor,
//     and the one friend of the door is mint_io_uring_ring.  A ring that
//     owns a descriptor and three mappings is a claim about what the
//     kernel gave, and only the setup call can make that claim.  The ring
//     holds its descriptor in a Handle of the kind IoRing (fixy/os/Handle.h)
//     and gives only its borrow, with the right ring_enter.  No member gives
//     an address of a map.  RingQueueDoor reaches the queues, for the requests
//     of fixy/concurrent/RingRequests.h.
//
//  4. The ring flags are a closed table, as the mapping tags are.  A
//     flag with no row is refused, so the mint never sets up a ring
//     without a flag that the caller asked for.
//
//  5. The zero-copy transfer is zerocopy_transfer, not a mint, because it
//     synthesizes nothing.  It takes the borrows of two handles, not two
//     ints, so it moves bytes only between descriptors that the caller
//     owns, from a file with the read right to a handle with the write
//     right.  It
//     asks again after a short transfer or EINTR, and the sendfile form
//     takes no destination offset, which sendfile does not read.  The two
//     offsets have two roles (side::SourceOffset and
//     side::DestinationOffset), so a call cannot swap them.
//
//  6. The door file src/fixy/os/Io.cpp holds the setup of the ring, its
//     maps and its release, its two queues, and the two transfers.  It
//     issues them with the raw primitive of foundation/os/Syscall.h, and it
//     is the one includer of <linux/io_uring.h>.  This header includes no
//     system header.  The setup of a ring, the call that enters it and
//     copy_file_range are feature calls of foundation/os/KernelFloor.h: an
//     older kernel gives enosys.

#include <fixy/Qtt.h>
#include <fixy/atoms/Os.h>
#include <fixy/atoms/Syscall.h>
#include <fixy/os/AtomPack.h>
#include <fixy/os/Fd.h>
#include <fixy/os/GrantKey.h>
#include <fixy/os/Handle.h>
#include <foundation/NoObject.h>
#include <foundation/Platform.h>
#include <foundation/algebra/Graded.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Frame.h>
#include <foundation/core/Index.h>
#include <foundation/core/Quantity.h>
#include <foundation/core/Record.h>
#include <foundation/core/Region.h>
#include <foundation/core/Side.h>
#include <foundation/core/Values.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Row.h>
#include <foundation/os/Errno.h>
#include <foundation/os/Fork.h>
#include <foundation/reflect/Members.h>

#include <cstddef>
#include <cstdint>
#include <meta>
#include <type_traits>
#include <utility>

namespace fixy::io {

// The facts of a ring, which its setup asks the kernel for and which the type of the ring holds: the
// counts of the entries of the two queues, and the IORING_SETUP_* bits.
struct RingShape final {
    std::uint32_t sq_entries = 0;
    std::uint32_t cq_entries = 0;
    std::uint32_t flag_bits = 0;

    friend constexpr bool operator==(RingShape const&, RingShape const&) noexcept = default;
};

template <RingShape Shape>
class IoUringRing;

// The two roles of an end and of an offset of a transfer.
namespace side {
// The descriptor that the transfer reads.
struct Source final {};
// The descriptor that the transfer writes.
struct Destination final {};
// The offset in the source, where the transfer starts to read.
struct SourceOffset final {};
// The offset in the destination, where the transfer starts to write.
struct DestinationOffset final {};
}  // namespace side

using SourceNumberOf = ::foundation::core::Side<side::Source, ::foundation::os::OpenNumber>;
using DestinationNumberOf = ::foundation::core::Side<side::Destination, ::foundation::os::OpenNumber>;
using SourceOffsetOf = ::foundation::core::Side<side::SourceOffset, ::fixy::fs::FileOffset>;
using DestinationOffsetOf = ::foundation::core::Side<side::DestinationOffset, ::fixy::fs::FileOffset>;

namespace detail {

// The IORING_SETUP_* bits of the ring flags, with the values of
// <linux/io_uring.h>.  The door file src/fixy/os/Io.cpp compares each value
// with that header.
inline constexpr std::uint32_t ring_setup_io_poll = 1U << 0;
inline constexpr std::uint32_t ring_setup_sq_poll = 1U << 1;
inline constexpr std::uint32_t ring_setup_coop_taskrun = 1U << 8;
inline constexpr std::uint32_t ring_setup_single_issuer = 1U << 12;
inline constexpr std::uint32_t ring_setup_defer_taskrun = 1U << 13;

// The keys of the calls of the door file src/fixy/os/Io.cpp
// (fixy/os/GrantKey.h).  A door takes them from its context.
using SendfileKey = ::fixy::GrantKey<::fixy::atom::syscall::SyscallId::sendfile>;
using CopyRangeKey = ::fixy::GrantKey<::fixy::atom::syscall::SyscallId::copy_file_range>;
using RingUnmapKey = ::fixy::GrantKey<::fixy::atom::syscall::SyscallId::munmap>;

// The keys of the setup of a ring: the setup call, the three maps, and the
// unmap of each map at the end of the ring.
struct RingSetupKeys final {
    [[no_unique_address]] ::fixy::GrantKey<::fixy::atom::syscall::SyscallId::io_uring_setup> setup;
    [[no_unique_address]] ::fixy::GrantKey<::fixy::atom::syscall::SyscallId::mmap> map;
    [[no_unique_address]] RingUnmapKey unmap;
};

// The transfers of the door file src/fixy/os/Io.cpp.  Each one moves at most
// length bytes, asks again after a short transfer or EINTR, and stops at the
// end of the source.  It gives the count that it moved, or the first other
// error of the kernel.

// sendfile from source_offset of source to the file position of destination.
// For a destination whose write can_raise SIGPIPE, the signal is blocked for
// the call.
[[nodiscard]] ::foundation::core::Result<std::size_t, ::foundation::os::Errno>
send_file_(SendfileKey key, DestinationNumberOf destination, SourceNumberOf source, SourceOffsetOf source_offset,
           std::size_t length, ::fixy::os::detail::PipeSignal signal) noexcept;

// copy_file_range from source_offset of source to destination_offset of
// destination.
[[nodiscard]] ::foundation::core::Result<std::size_t, ::foundation::os::Errno>
copy_file_range_(CopyRangeKey key, SourceNumberOf source, SourceOffsetOf source_offset, DestinationNumberOf destination,
                 DestinationOffsetOf destination_offset, std::size_t length) noexcept;

}  // namespace detail

// An atom pack engages exactly one engine.  Only IoUring reaches a mint
// here, so a tag added to fixy::io::engine later is refused rather than
// admitted.  A concept cannot be specialized, so no class of a caller can
// pass for io_uring.
template <typename E>
concept EngineIsIoUring = std::is_same_v<E, engine::IoUring>;

// Only the two primitives with a uniform fd-to-fd signature are
// reachable from a transfer here.  splice(2) needs a pipe as intermediary
// and send(MSG_ZEROCOPY) needs socket-message arguments, so neither has
// a shape this call can take.
inline constexpr std::meta::info simple_transfer_tags[] = {^^zerocopy::Sendfile, ^^zerocopy::CopyFileRange};

template <typename Z>
concept SimpleTransfer = ::fixy::atom_pack::names_tag(simple_transfer_tags, ^^Z);

// The IORING_SETUP_* bit of each ring flag.  These are bits of one setup
// word, so a pack may engage several flags and they fold together.  A
// tag reaches io_uring_setup only through a row of this table, and
// fixy/os/AtomPack.h says why a table is closed.  A map that answers
// zero for an unknown flag sets up a ring without the flag the caller
// asked for.
inline constexpr ::fixy::atom_pack::tag_row<std::uint32_t> ring_flag_table[] = {
    {^^ring_flag::IoPoll, detail::ring_setup_io_poll},
    {^^ring_flag::SqPoll, detail::ring_setup_sq_poll},
    {^^ring_flag::SingleIssuer, detail::ring_setup_single_issuer},
    {^^ring_flag::CoopTaskrun, detail::ring_setup_coop_taskrun},
    {^^ring_flag::DeferTaskrun, detail::ring_setup_defer_taskrun},
};

// A flag is known when the table has a row.  The walk at the foot of this
// header checks that each tag fixy::io::ring_flag declares has a row.
template <typename F>
concept MappedRingFlag = ::fixy::atom_pack::has_row(ring_flag_table, ^^F);

// The bit of a flag that has a row.  The lookup is a function and not a
// variable template, because a caller can specialize a variable template
// for one flag and give it a bit of its own.
[[nodiscard]] consteval std::uint32_t ring_flag_bits_of(std::meta::info flag_tag) noexcept {
    return ::fixy::atom_pack::value_for(ring_flag_table, flag_tag);
}

namespace detail {

namespace eff = ::foundation::effects;

template <typename A>
inline constexpr bool is_engine_atom_v = ::fixy::atom_pack::IsAtomOf<A, ^^::fixy::atom::io::engine>;
template <typename A>
inline constexpr bool is_zerocopy_atom_v = ::fixy::atom_pack::IsAtomOf<A, ^^::fixy::atom::io::zerocopy>;
template <typename A>
inline constexpr bool is_ring_flag_atom_v = ::fixy::atom_pack::IsAtomOf<A, ^^::fixy::atom::io::ring_flag>;
template <typename A>
inline constexpr bool is_sq_entries_atom_v = ::fixy::atom_pack::IsAtomOf<A, ^^::fixy::atom::io::sq_entries>;
template <typename A>
inline constexpr bool is_cq_entries_atom_v = ::fixy::atom_pack::IsAtomOf<A, ^^::fixy::atom::io::cq_entries>;

template <typename A>
struct extract_engine {
    using type = void;
};
template <typename E>
struct extract_engine<::fixy::atom::io::engine<E>> {
    using type = E;
};
template <typename A>
using extract_engine_t = typename extract_engine<A>::type;

template <typename A>
struct extract_zerocopy {
    using type = void;
};
template <typename Z>
struct extract_zerocopy<::fixy::atom::io::zerocopy<Z>> {
    using type = Z;
};
template <typename A>
using extract_zerocopy_t = typename extract_zerocopy<A>::type;

template <typename A>
struct extract_ring_flag {
    using type = void;
};
template <typename F>
struct extract_ring_flag<::fixy::atom::io::ring_flag<F>> {
    using type = F;
};
template <typename A>
using extract_ring_flag_t = typename extract_ring_flag<A>::type;

template <typename... Atoms>
inline constexpr bool has_sq_entries_atom_v = (is_sq_entries_atom_v<Atoms> || ...);
template <typename... Atoms>
inline constexpr bool has_cq_entries_atom_v = (is_cq_entries_atom_v<Atoms> || ...);

template <typename... Atoms>
struct engine_of {
    using type = void;
};
template <typename First, typename... Rest>
struct engine_of<First, Rest...> {
    using type =
        std::conditional_t<is_engine_atom_v<First>, extract_engine_t<First>, typename engine_of<Rest...>::type>;
};
template <typename... Atoms>
using engine_of_t = typename engine_of<Atoms...>::type;

template <typename... Atoms>
struct zerocopy_of {
    using type = void;
};
template <typename First, typename... Rest>
struct zerocopy_of<First, Rest...> {
    using type =
        std::conditional_t<is_zerocopy_atom_v<First>, extract_zerocopy_t<First>, typename zerocopy_of<Rest...>::type>;
};
template <typename... Atoms>
using zerocopy_of_t = typename zerocopy_of<Atoms...>::type;

// Exactly one entries atom of each kind is engaged, and the rest
// contribute zero, so the fold is a sum.
//
// A partial specialization rather than a ternary over is_*_atom_v: a
// ternary instantiates both arms, so `A::value` would be looked up on
// an atom that has no such member and the read would be a hard error
// rather than a zero.
template <typename A>
struct atom_sq_entries : std::integral_constant<std::uint32_t, 0> {};
template <std::uint32_t N>
struct atom_sq_entries<::fixy::atom::io::sq_entries<N>> : std::integral_constant<std::uint32_t, N> {};
template <typename A>
inline constexpr std::uint32_t atom_sq_entries_v = atom_sq_entries<std::remove_cvref_t<A>>::value;

template <typename A>
struct atom_cq_entries : std::integral_constant<std::uint32_t, 0> {};
template <std::uint32_t N>
struct atom_cq_entries<::fixy::atom::io::cq_entries<N>> : std::integral_constant<std::uint32_t, N> {};
template <typename A>
inline constexpr std::uint32_t atom_cq_entries_v = atom_cq_entries<std::remove_cvref_t<A>>::value;

template <typename... Atoms>
inline constexpr std::uint32_t sq_entries_of_v = (atom_sq_entries_v<Atoms> + ... + 0u);

// Zero means "kernel default", which is twice the submission count.
template <typename... Atoms>
inline constexpr std::uint32_t cq_entries_of_v = (atom_cq_entries_v<Atoms> + ... + 0u);

[[nodiscard]] inline constexpr bool is_pow2_(std::uint32_t value) noexcept {
    return value > 0 && (value & (value - 1)) == 0;
}

template <typename... Atoms>
inline constexpr bool sq_entries_is_pow2_v =
    has_sq_entries_atom_v<Atoms...> && is_pow2_(sq_entries_of_v<Atoms...>) && sq_entries_of_v<Atoms...> <= 32768;

// The kernel refuses a completion queue that is smaller than the submission queue.
template <typename... Atoms>
inline constexpr bool cq_entries_is_pow2_or_default_v =
    !has_cq_entries_atom_v<Atoms...>
    || (is_pow2_(cq_entries_of_v<Atoms...>) && cq_entries_of_v<Atoms...> <= 65536
        && cq_entries_of_v<Atoms...> >= sq_entries_of_v<Atoms...>);

template <typename A>
[[nodiscard]] consteval std::uint32_t atom_ring_flag_bits() noexcept {
    // A discarded statement, not a conditional expression: a conditional
    // instantiates the bits of the void tag a non-flag atom names.
    if constexpr (is_ring_flag_atom_v<A>) {
        return ::fixy::io::ring_flag_bits_of(^^extract_ring_flag_t<std::remove_cvref_t<A>>);
    } else {
        return 0u;
    }
}

template <typename A>
inline constexpr std::uint32_t atom_ring_flag_bits_v = atom_ring_flag_bits<A>();

template <typename... Atoms>
[[nodiscard]] consteval std::uint32_t fold_ring_flags() noexcept {
    std::uint32_t acc = 0;
    ((acc |= atom_ring_flag_bits_v<Atoms>), ...);
    return acc;
}

// An atom of another kind is not a ring-flag atom, so it answers true
// and the fold is a conjunction over the whole pack.
template <typename A>
inline constexpr bool ring_flag_atom_is_known_v =
    !is_ring_flag_atom_v<A> || ::fixy::io::MappedRingFlag<extract_ring_flag_t<std::remove_cvref_t<A>>>;

template <typename... Atoms>
inline constexpr bool all_ring_flags_known_v = (ring_flag_atom_is_known_v<Atoms> && ... && true);

// The shape of a ring with the atoms.  With no atom of the completion count, the kernel gives twice
// the submission count.
template <typename... Atoms>
[[nodiscard]] consteval RingShape ring_shape_of() noexcept {
    return RingShape{.sq_entries = sq_entries_of_v<Atoms...>,
                     .cq_entries =
                         has_cq_entries_atom_v<Atoms...> ? cq_entries_of_v<Atoms...> : 2 * sq_entries_of_v<Atoms...>,
                     .flag_bits = fold_ring_flags<Atoms...>()};
}

}  // namespace detail

// The ring that mint_io_uring_ring of the atoms gives.
template <typename... Atoms>
using RingOf = IoUringRing<detail::ring_shape_of<Atoms...>()>;

// A ring engages one engine, one submission count and at most one
// completion count.  A ring flag may appear once each, and two different
// flags fold together.  The repeat rule reads the pack, so a flag added
// to fixy::io::ring_flag later is covered with no list to extend.
template <typename Ctx, typename... Atoms>
concept CtxFitsIoUringMint = ::fixy::atom_pack::CtxAdmitsAtomRow<Ctx, Atoms...>
                          && ::fixy::atom_pack::HasOneAtomOf<^^::fixy::atom::io::engine, Atoms...>
                          && EngineIsIoUring<detail::engine_of_t<Atoms...>>
                          && ::fixy::atom_pack::HasOneAtomOf<^^::fixy::atom::io::sq_entries, Atoms...>
                          && detail::sq_entries_is_pow2_v<Atoms...>
                          && ::fixy::atom_pack::HasAtMostOneAtomOf<^^::fixy::atom::io::cq_entries, Atoms...>
                          && detail::cq_entries_is_pow2_or_default_v<Atoms...>
                          && !::fixy::atom_pack::RepeatsAnAtomOf<^^::fixy::atom::io::ring_flag, Atoms...>
                          && detail::all_ring_flags_known_v<Atoms...>
                          && ::fixy::ContextAdmitsCall<::fixy::atom::syscall::SyscallId::io_uring_setup, Ctx>
                          && ::fixy::ContextAdmitsCall<::fixy::atom::syscall::SyscallId::mmap, Ctx>
                          && ::fixy::ContextAdmitsCall<::fixy::atom::syscall::SyscallId::munmap, Ctx>;

template <typename Ctx, typename... Atoms>
concept CtxFitsZerocopyTransfer = ::fixy::atom_pack::CtxAdmitsAtomRow<Ctx, Atoms...>
                               && ::fixy::atom_pack::HasOneAtomOf<^^::fixy::atom::io::zerocopy, Atoms...>
                               && SimpleTransfer<detail::zerocopy_of_t<Atoms...>>;

// One gate for each form of the transfer below, because the two forms
// take different offsets.
template <typename Ctx, typename... Atoms>
concept CtxFitsSendfileTransfer =
    CtxFitsZerocopyTransfer<Ctx, Atoms...> && std::is_same_v<detail::zerocopy_of_t<Atoms...>, zerocopy::Sendfile>
    && ::fixy::ContextAdmitsCall<::fixy::atom::syscall::SyscallId::sendfile, Ctx>;

template <typename Ctx, typename... Atoms>
concept CtxFitsCopyRangeTransfer =
    CtxFitsZerocopyTransfer<Ctx, Atoms...> && std::is_same_v<detail::zerocopy_of_t<Atoms...>, zerocopy::CopyFileRange>
    && ::fixy::ContextAdmitsCall<::fixy::atom::syscall::SyscallId::copy_file_range, Ctx>;

class IoRingDoor;

// The rights of the descriptor of a ring: io_uring_enter and
// io_uring_register.  The handle of a ring, and its borrow.
using IoRingHandle = ::fixy::os::Handle<::fixy::os::kind::IoRing, ::fixy::os::RightSet::ring_enter>;
using IoRingRef = ::fixy::os::HandleRef<::fixy::os::kind::IoRing, ::fixy::os::RightSet::ring_enter>;

// A count of the entries of a queue of a ring.
using RingEntryCount = ::foundation::core::Quantity<::foundation::core::unit::Element, std::uint32_t>;

// Where the completion ring of a ring lives.  With IORING_FEAT_SINGLE_MMAP
// the kernel gives one map that holds the two rings, and the end of the ring
// unmaps it one time.
enum class CompletionMap : std::uint8_t {
    own_map,
    in_submission_map
};

// The count of bytes of each of the three maps of a ring, and the place of its
// completion ring.  It holds no address, so no reader of it reaches a map.
// submission_ring counts the bytes of the map of the submission ring, and
// completion_ring counts the bytes of the completion ring, its entries
// included.  When completion_map is in_submission_map, the map of the
// submission ring holds the two rings.
struct RingLayout final {
    ::foundation::core::ByteCount submission_ring{0};
    ::foundation::core::ByteCount completion_ring{0};
    ::foundation::core::ByteCount submission_entries{0};
    CompletionMap completion_map = CompletionMap::own_map;
};

namespace detail {

// The maps of a ring that the kernel gave: the address and the count of bytes
// of each of the three maps.  When cq_map is in_submission_map, cq_ring is
// sq_ring, and the map holds the two rings.  The four addresses after the maps
// lie inside of them: the tail and the order of the submission queue, and the
// head and the tail of the completion queue with its entries.
//
// The mark names_data_bytes (the erased object of foundation/core/Frame.h):
// each pointer to void names a map that the kernel shares with the ring, and
// no object of the program.  The struct has no member function, so no door of
// it gives an object back.
struct[[= ::foundation::core::names_data_bytes{}]] RingParts {
    void* sq_ring = nullptr;
    std::size_t sq_size = 0;
    void* cq_ring = nullptr;
    std::size_t cq_size = 0;
    void* sqes = nullptr;
    std::size_t sqes_size = 0;
    void* sq_tail = nullptr;
    void* sq_order = nullptr;
    void* cq_head = nullptr;
    void* cq_tail = nullptr;
    void* cqes = nullptr;
    CompletionMap cq_map = CompletionMap::own_map;
};

}  // namespace detail

// The owner of the maps of one ring.  Its end unmaps each map that it holds,
// in src/fixy/os/Io.cpp, with the key of munmap that the setup took from the
// context of the mint.  The setup of IoRingDoor puts each map into it at
// once, so an error path of the setup unmaps no map by hand.  Its fields and
// its constructor are private, and its friends are the door and the ring, so
// no caller hands it an address that its end unmaps.
class RingMaps final {
    detail::RingParts parts_{};
    [[no_unique_address]] detail::RingUnmapKey unmap_key_;

    friend class IoRingDoor;
    friend class RingQueueDoor;
    template <RingShape Shape>
    friend class IoUringRing;

    // Unmaps each map of parts_ that is not null, and the map of the
    // completion ring only when it has a map of its own.
    void unmap_() noexcept;

    // The owner of no map yet, with the key of its unmaps.
    explicit RingMaps(detail::RingUnmapKey key) noexcept : unmap_key_{key} {}

public:
    RingMaps(RingMaps const&) = delete("a map has one owner: a copy would unmap it two times");
    RingMaps& operator=(RingMaps const&) = delete("a map has one owner: a copy would unmap it two times");

    // A move takes the maps, and the source holds none.
    RingMaps(RingMaps&& other) noexcept
        : parts_{::foundation::core::exchange(other.parts_, detail::RingParts{})}, unmap_key_{other.unmap_key_} {}

    RingMaps& operator=(RingMaps&& other) noexcept {
        if (this != &other) {
            unmap_();
            parts_ = ::foundation::core::exchange(other.parts_, detail::RingParts{});
        }
        return *this;
    }

    ~RingMaps() noexcept { unmap_(); }
};

// The descriptor and the three maps of one ring of io_uring.  The maps end
// first, and then the handle closes the descriptor.
//
// The constructor is private.  With a public one, a caller who never
// called io_uring_setup could give it a descriptor and maps that it chose,
// and the end of the ring would close and unmap them.  Only the setup call
// knows what the kernel gave, so only the setup call builds a ring.
// IoRingDoor is the one friend, and its one friend is mint_io_uring_ring.  A
// Result of a ring needs the complete class, so the door, which comes after
// the class, builds the ring.
//
// No member gives an address of a map.  The borrow of the descriptor holds
// only the right ring_enter, so no door of a file reads or writes the ring.
// A ring holds the key of munmap of its maps, so no empty ring exists outside
// a move.
//
// The type holds the counts and the flags of the ring, and the setup compares
// the counts with the ones that the kernel gave.  So a door of the requests
// asks for a flag at compile time and reads no count.
//
// A ring stays on its thread, as its handle does.  A ring with the flag
// SingleIssuer needs that: the kernel takes the calls of the thread that set
// it up and refuses each other thread.
//
// A child after a fork has a copy of the ring, and the maps of the copy are the
// memory of the ring of the parent.  So the ring keeps the process that set it
// up (OwnerProcess of foundation/os/Fork.h), and is_of_this_process is false in
// the child.  The requests ask it before each use of the queues.  The end of
// the copy unmaps the maps of the child and closes its descriptor, and the ring
// of the parent goes on.
template <RingShape Shape>
class [[nodiscard]] IoUringRing {
    ::foundation::os::OwnerProcess process_;
    // The handle first, so the maps end before the close.
    IoRingHandle ring_{};
    RingMaps maps_;

    IoUringRing(::foundation::os::OwnerProcess process, IoRingHandle&& ring, RingMaps&& maps) noexcept
        : process_{process}, ring_{std::move(ring)}, maps_{std::move(maps)} {}

    friend class IoRingDoor;
    friend class RingQueueDoor;

public:
    static constexpr RingShape shape = Shape;

    IoUringRing(IoUringRing const&) = delete("a ring has one owner: a copy would close and unmap it two times");
    IoUringRing&
    operator=(IoUringRing const&) = delete("a ring has one owner: a copy would close and unmap it two times");

    // A move takes the descriptor and the maps, and the source holds none.
    IoUringRing(IoUringRing&&) noexcept = default;
    IoUringRing& operator=(IoUringRing&&) noexcept = default;
    ~IoUringRing() = default;

    [[nodiscard]] bool is_open() const noexcept { return ring_.is_open(); }

    // True in the process that set the ring up, and false in a child after a fork.  A program in the
    // child sets up a ring of its own.  Complexity: one acquire load, and no call of the kernel.
    [[nodiscard]] bool is_of_this_process() const noexcept { return process_.is_caller(); }

    // The borrow of the descriptor of the ring (the borrow of fixy/os/Handle.h).
    [[nodiscard]] IoRingRef ref() const& noexcept { return ring_.ref(); }
    void ref() const&& = delete("the borrow of a temporary ring dangles at the end of the full expression");

    // The counts of entries that the kernel gave.
    [[nodiscard]] static constexpr RingEntryCount sq_entries() noexcept { return RingEntryCount{Shape.sq_entries}; }
    [[nodiscard]] static constexpr RingEntryCount cq_entries() noexcept { return RingEntryCount{Shape.cq_entries}; }

    // The counts of bytes of the maps.  The empty ring gives zero counts.
    [[nodiscard]] RingLayout layout() const noexcept {
        return RingLayout{.submission_ring = ::foundation::core::ByteCount{maps_.parts_.sq_size},
                          .completion_ring = ::foundation::core::ByteCount{maps_.parts_.cq_size},
                          .submission_entries = ::foundation::core::ByteCount{maps_.parts_.sqes_size},
                          .completion_map = maps_.parts_.cq_map};
    }
};

// Declared before the door so the door can name it as its one friend.  The
// result holds the ring, or the error of the setup of the kernel.
//
// A kernel can refuse the setup in three ways, and the caller then makes the
// plain calls of fixy/os/Fs.h: enosys for a kernel with no io_uring, eperm for
// one that forbids it, as many containers do, and einval for one that is older
// than a flag of the ring.
template <typename... Atoms, ::foundation::effects::IsCtx Ctx>
    requires CtxFitsIoUringMint<Ctx, Atoms...>
[[nodiscard]] ::foundation::core::Result<Linear<RingOf<Atoms...>>, ::foundation::os::Errno>
mint_io_uring_ring(Ctx const&) noexcept;

// The door to the setup of a ring.  No object of it exists.  Its member is
// private, and its one friend is mint_io_uring_ring, so a ring comes only
// from that mint, after its gate.
//
// The trailing return type is necessary: fixy/os/CpuPinned.h gives the
// parse reason.
class IoRingDoor final : ::foundation::NoObject<IoRingDoor> {
    template <typename... FriendAtoms, ::foundation::effects::IsCtx FriendCtx>
        requires CtxFitsIoUringMint<FriendCtx, FriendAtoms...>
    friend auto mint_io_uring_ring(FriendCtx const&) noexcept
        -> ::foundation::core::Result<Linear<RingOf<FriendAtoms...>>, ::foundation::os::Errno>;

    // The descriptor and the maps of a ring that the kernel gave.
    using Resources = ::foundation::core::Record<IoRingHandle, RingMaps>;

    // The setup of a ring, in src/fixy/os/Io.cpp.  It makes a ring with the
    // counts and the flags of shape.  It maps the submission ring, the
    // completion ring and the submission entries, and it gives only what the
    // kernel gave.  The layout that the kernel gives is outside data, so the
    // door checks it once: each count is the count of the shape, and each field
    // of a ring lies inside the ring.  A layout that fails the check gives
    // eproto.  On an error the parts that it made end, and it gives the error.
    // KEYS are the keys of the calls of the setup and of the end of the ring.
    [[nodiscard]] static ::foundation::core::Result<Resources, ::foundation::os::Errno>
    set_up_(detail::RingSetupKeys keys, RingShape shape) noexcept;

    // The ring of the shape Shape from that setup.  It takes the process first, so a child of a fork in
    // the setup never owns the ring of its parent.
    template <RingShape Shape>
    [[nodiscard]] static ::foundation::core::Result<Linear<IoUringRing<Shape>>, ::foundation::os::Errno>
    make_(detail::RingSetupKeys keys) noexcept {
        CRUCIBLE_TRY(process, ::foundation::os::OwnerProcess::try_begin());
        CRUCIBLE_TRY(made, set_up_(keys, Shape));
        auto [handle, maps] = std::move(made);
        return mint_linear<IoUringRing<Shape>>(IoUringRing<Shape>{process, std::move(handle), std::move(maps)});
    }
};

template <typename... Atoms, ::foundation::effects::IsCtx Ctx>
    requires CtxFitsIoUringMint<Ctx, Atoms...>
[[nodiscard]] ::foundation::core::Result<Linear<RingOf<Atoms...>>, ::foundation::os::Errno>
mint_io_uring_ring(Ctx const& ctx) noexcept {
    detail::RingSetupKeys const keys{.setup =
                                         ::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::io_uring_setup>(ctx),
                                     .map = ::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::mmap>(ctx),
                                     .unmap = ::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::munmap>(ctx)};
    return IoRingDoor::make_<detail::ring_shape_of<Atoms...>()>(keys);
}

// The key of the call that submits the requests of a ring and waits for their ends.
using RingEnterKey = ::fixy::GrantKey<::fixy::atom::syscall::SyscallId::io_uring_enter>;

// The end of a transfer that did not move each byte of its buffer.  With an error, the kernel gives no
// count, and a part of the bytes can have moved.  With no error, it moved the first bytes and stopped: a
// read at the end of the file, a write at a limit of the size of a file, on a full device or before a
// device error, and each transfer of more bytes than one call of the kernel moves.
struct ShortTransfer final {
    ::foundation::core::ByteCount moved{0};
    ::foundation::core::Option<::foundation::os::Errno> error{::foundation::core::none};
};

// The end of a transfer that a ring made.  The value states that each byte of the buffer moved, and it is
// their count.  So a caller cannot take a short write for a whole one.
using TransferEnd = ::foundation::core::Result<::foundation::core::ByteCount, ShortTransfer>;

namespace detail {

// What a request of a ring does with its bytes.
enum class RingTransfer : std::uint8_t {
    // It reads the file and writes the bytes.
    read_file,
    // It reads the bytes and writes the file.
    write_file,
    // It reads the bytes and writes the file, and it ends after these bytes are on the disk.
    write_file_synced,
    // It puts the entries of a directory on the disk.  It has no bytes and no offset.
    sync_directory,
};

// The end of one request that the kernel reports: the number that the request had in its entry, and
// the count of the bytes that it moved or its error.
struct RingReport final {
    std::uint64_t request = 0;
    ::foundation::core::Result<::foundation::core::ByteCount, ::foundation::os::Errno> moved{
        ::foundation::core::ByteCount{0}};
};

}  // namespace detail

// A ring whose own thread submits its requests and collects their ends.  The kernel does the work of an
// end only inside of a call of this thread, and no thread of the kernel reads the queues.
template <RingShape Shape>
concept CollectsOnItsThread = (Shape.flag_bits & (detail::ring_setup_single_issuer | detail::ring_setup_defer_taskrun))
                               == (detail::ring_setup_single_issuer | detail::ring_setup_defer_taskrun)
                           && (Shape.flag_bits & (detail::ring_setup_io_poll | detail::ring_setup_sq_poll)) == 0;

// The class whose key opens the queues of a ring: a class of the base, which counts the requests that
// the kernel has.  RingRequests of fixy/concurrent/RingRequests.h and the batch of durable files of
// fixy/os/DurableBatch.h make their keys for this door.
template <class Requests>
concept CountsRingRequests = std::is_class_v<Requests> && ::foundation::reflect::is_class_of_the_base_(^^Requests);

// The door to the queues of a ring, in src/fixy/os/Io.cpp.  No object of it exists.  Each public member
// takes a key that only the class of the requests makes.
//
// A request has the number of its entry in the submission queue.  The ring has no thread of the kernel
// that reads the queue, so the kernel reads it only in enter.  Each member runs on the thread of the
// ring, in the process of the ring: the queues in a child after a fork are the ones of the parent.  The
// class of the requests asks is_of_this_process first.
class RingQueueDoor final : ::foundation::NoObject<RingQueueDoor> {
    template <CountsRingRequests Requests>
    using Key = ::foundation::algebra::grade_key<Requests>;

public:
    // Writes the entry of a request, and puts it at the end of the submission queue.  The entry holds
    // the address of the bytes as a number, and it names no file yet.  No request that the kernel did
    // not take yet has the same number.  The kernel moves at most the largest count of one call, so a
    // longer run gives a short count.
    template <CountsRingRequests Requests, RingShape Shape>
    static void queue(Key<Requests> const& /*key*/, IoUringRing<Shape>& ring, detail::RingTransfer transfer,
                      ::foundation::core::Index<Shape.sq_entries> request,
                      ::foundation::core::View<std::byte const> bytes, ::fixy::fs::FileOffset offset) noexcept {
        queue_entry_(ring.maps_.parts_, Shape.sq_entries - 1, transfer, request.raw(), bytes, offset);
    }

    // Takes the last request off the end of the submission queue, which holds one that the kernel did
    // not take, and gives its number.
    template <CountsRingRequests Requests, RingShape Shape>
    [[nodiscard]] static std::uint32_t unqueue(Key<Requests> const& /*key*/, IoUringRing<Shape>& ring) noexcept {
        return unqueue_entry_(ring.maps_.parts_, Shape.sq_entries - 1);
    }

    // Gives the last QUEUED requests of the submission queue to the kernel, and waits until the
    // completion queue holds WAITS ends.  It first writes the number of the file into each entry, from
    // the stamp of the request.  A stamp that is not current gives -1, and the request then ends with
    // ebadf.  The value is the count of the requests that the kernel took.
    template <CountsRingRequests Requests, RingShape Shape>
    [[nodiscard]] static ::foundation::core::Result<RingEntryCount, ::foundation::os::Errno>
    enter(Key<Requests> const& /*key*/, RingEnterKey enter_key, IoUringRing<Shape>& ring,
          ::foundation::core::View<::fixy::fs::DescriptorStamp const, Shape.sq_entries> files, RingEntryCount queued,
          RingEntryCount waits) noexcept {
        return enter_queue_(enter_key, ring.ring_, ring.maps_.parts_, files, queued, waits);
    }

    // Takes the first end off the completion queue, or gives no value for an empty one.
    template <CountsRingRequests Requests, RingShape Shape>
    [[nodiscard]] static ::foundation::core::Option<detail::RingReport> take_end(Key<Requests> const& /*key*/,
                                                                                 IoUringRing<Shape>& ring) noexcept {
        return take_report_(ring.maps_.parts_, Shape.cq_entries - 1);
    }

private:
    static void queue_entry_(detail::RingParts const& parts, std::uint32_t mask, detail::RingTransfer transfer,
                             std::size_t request, ::foundation::core::View<std::byte const> bytes,
                             ::fixy::fs::FileOffset offset) noexcept;
    [[nodiscard]] static std::uint32_t unqueue_entry_(detail::RingParts const& parts, std::uint32_t mask) noexcept;
    [[nodiscard]] static ::foundation::core::Result<RingEntryCount, ::foundation::os::Errno>
    enter_queue_(RingEnterKey key, IoRingHandle const& ring, detail::RingParts const& parts,
                 ::foundation::core::View<::fixy::fs::DescriptorStamp const> files, RingEntryCount queued,
                 RingEntryCount waits) noexcept;
    [[nodiscard]] static ::foundation::core::Option<detail::RingReport> take_report_(detail::RingParts const& parts,
                                                                                     std::uint32_t mask) noexcept;
};

// A transfer moves the bytes of one descriptor to another inside the
// kernel.  It is not a mint: it acts on two descriptors that the caller
// owns, and it synthesizes nothing.
//
// One call can move fewer bytes than it asked for, and a signal can stop
// it before it moves any.  Each form asks again for the rest until the
// length is moved, the source ends, or an error other than EINTR occurs.
// It returns the count that it moved, and a count short of the length
// means that the source ended.  Another error returns its code and not
// the count, so after an error the destination can hold a part of the
// bytes.  The source is a file with the read right, and the destination a
// handle with the write right.  The borrow of a handle that holds no
// descriptor gives ebadf, and the transfer makes no system call.

// sendfile writes at the file position of the destination and moves it,
// so this form takes no destination offset.  It reads the source from
// source_offset and does not move the file position of the source.  The
// destination is a file or a socket.  A sendfile to a socket with no reader
// gives epipe, and the thread gets no SIGPIPE (the pipe signal of
// foundation/os/PipeSignal.h).  A sendfile to a regular file takes no block of
// the signal.
template <typename... Atoms, ::fixy::os::RightSet SourceRights, class DestinationKind,
          ::fixy::os::RightSet DestinationRights, ::foundation::effects::IsCtx Ctx>
    requires CtxFitsSendfileTransfer<Ctx, Atoms...> && ::fixy::os::HoldsRights<SourceRights, ::fixy::os::RightSet::read>
          && ::fixy::os::HoldsRights<DestinationRights, ::fixy::os::RightSet::write>
[[nodiscard]] inline ::foundation::core::Result<::foundation::core::ByteCount, ::foundation::os::Errno>
zerocopy_transfer(Ctx const& ctx, ::fixy::os::HandleRef<::fixy::os::kind::File, SourceRights> source,
                  ::fixy::os::HandleRef<DestinationKind, DestinationRights> destination,
                  ::foundation::core::ByteCount length,
                  SourceOffsetOf source_offset = SourceOffsetOf{::fixy::fs::FileOffset{0}}) noexcept {
    CRUCIBLE_TRY(from, ::fixy::os::detail::HandleDoor::number_of(source));
    CRUCIBLE_TRY(to, ::fixy::os::detail::HandleDoor::number_of(destination));
    return detail::send_file_(::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::sendfile>(ctx),
                              DestinationNumberOf{to}, SourceNumberOf{from}, source_offset, length.raw(),
                              ::fixy::os::detail::pipe_signal_of_(^^DestinationKind))
        .map([](std::size_t moved) noexcept { return ::foundation::core::ByteCount{moved}; });
}

// copy_file_range reads from source_offset and writes at
// destination_offset, and it moves neither file position.  The two ends are
// files.
template <typename... Atoms, ::fixy::os::RightSet SourceRights, ::fixy::os::RightSet DestinationRights,
          ::foundation::effects::IsCtx Ctx>
    requires CtxFitsCopyRangeTransfer<Ctx, Atoms...>
          && ::fixy::os::HoldsRights<SourceRights, ::fixy::os::RightSet::read>
          && ::fixy::os::HoldsRights<DestinationRights, ::fixy::os::RightSet::write>
[[nodiscard]] inline ::foundation::core::Result<::foundation::core::ByteCount, ::foundation::os::Errno>
zerocopy_transfer(Ctx const& ctx, ::fixy::os::HandleRef<::fixy::os::kind::File, SourceRights> source,
                  ::fixy::os::HandleRef<::fixy::os::kind::File, DestinationRights> destination,
                  ::foundation::core::ByteCount length,
                  SourceOffsetOf source_offset = SourceOffsetOf{::fixy::fs::FileOffset{0}},
                  DestinationOffsetOf destination_offset = DestinationOffsetOf{::fixy::fs::FileOffset{0}}) noexcept {
    CRUCIBLE_TRY(from, ::fixy::os::detail::HandleDoor::number_of(source));
    CRUCIBLE_TRY(to, ::fixy::os::detail::HandleDoor::number_of(destination));
    return detail::copy_file_range_(::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::copy_file_range>(ctx),
                                    SourceNumberOf{from}, source_offset, DestinationNumberOf{to}, destination_offset,
                                    length.raw())
        .map([](std::size_t moved) noexcept { return ::foundation::core::ByteCount{moved}; });
}

}  // namespace fixy::io

namespace fixy::io::detail::io_surface_invariants {

// These two checks stay in this header, and the other checks are in its
// check file.  Each one calls the lookup of a closed list or a closed
// table in each translation unit that includes this header.
// fixy/os/AtomPack.h says why that call must come before the code of the
// includer.
static_assert(SimpleTransfer<zerocopy::Sendfile>);

// Every tag fixy::io::ring_flag declares has an IORING_SETUP_* row in the
// table.  The known-flag concept reads the table, so this walk is the
// check that no declared tag is missing from it.
static_assert(::fixy::atom_pack::every_tag_in_satisfies<^^::fixy::io::ring_flag,
                                                        [](std::meta::info flag_tag) consteval {
                                                          return ::fixy::atom_pack::has_row(ring_flag_table, flag_tag);
                                                        }>(),
              "fixy/os/Io.h: a tag declared in fixy::io::ring_flag has no row in ring_flag_table, so the gate "
              "refuses every ring that names it.");

}  // namespace fixy::io::detail::io_surface_invariants
