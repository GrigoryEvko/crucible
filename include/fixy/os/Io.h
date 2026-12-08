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
//     an address of a map.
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
//     maps and its release, and the two transfers.  It issues them with
//     the raw primitive of foundation/os/Syscall.h, and it is the one
//     includer of <linux/io_uring.h>.  This header includes no system
//     header.  The setup of a ring and copy_file_range are feature calls
//     of foundation/os/KernelFloor.h: an older kernel gives enosys.

#include <fixy/Qtt.h>
#include <fixy/atoms/Os.h>
#include <fixy/atoms/Syscall.h>
#include <fixy/os/AtomPack.h>
#include <fixy/os/Fd.h>
#include <fixy/os/GrantKey.h>
#include <fixy/os/Handle.h>
#include <foundation/NoObject.h>
#include <foundation/Platform.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Frame.h>
#include <foundation/core/Quantity.h>
#include <foundation/core/Side.h>
#include <foundation/core/Values.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Row.h>
#include <foundation/os/Errno.h>

#include <cstddef>
#include <cstdint>
#include <meta>
#include <type_traits>
#include <utility>

namespace fixy::io {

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

template <typename... Atoms>
inline constexpr bool cq_entries_is_pow2_or_default_v =
    !has_cq_entries_atom_v<Atoms...> || (is_pow2_(cq_entries_of_v<Atoms...>) && cq_entries_of_v<Atoms...> <= 65536);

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

}  // namespace detail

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
// of each of the three maps, and the two counts of entries.  When cq_map is
// in_submission_map, cq_ring is sq_ring, and the map holds the two rings.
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
    std::uint32_t sq_entries = 0;
    std::uint32_t cq_entries = 0;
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
class [[nodiscard]] IoUringRing {
    // The handle first, so the maps end before the close.
    IoRingHandle ring_{};
    RingMaps maps_;

    IoUringRing(IoRingHandle&& ring, RingMaps&& maps) noexcept : ring_{std::move(ring)}, maps_{std::move(maps)} {}

    friend class IoRingDoor;

public:
    IoUringRing(IoUringRing const&) = delete("a ring has one owner: a copy would close and unmap it two times");
    IoUringRing&
    operator=(IoUringRing const&) = delete("a ring has one owner: a copy would close and unmap it two times");

    // A move takes the descriptor and the maps, and the source holds none.
    IoUringRing(IoUringRing&&) noexcept = default;
    IoUringRing& operator=(IoUringRing&&) noexcept = default;
    ~IoUringRing() = default;

    [[nodiscard]] bool is_open() const noexcept { return ring_.is_open(); }

    // The borrow of the descriptor of the ring (the borrow of fixy/os/Handle.h).
    [[nodiscard]] IoRingRef ref() const& noexcept { return ring_.ref(); }
    void ref() const&& = delete("the borrow of a temporary ring dangles at the end of the full expression");

    // The counts of entries that the kernel gave.  The kernel rounds a count up
    // to a power of two.  The empty ring gives zero.
    [[nodiscard]] RingEntryCount sq_entries() const noexcept { return RingEntryCount{maps_.parts_.sq_entries}; }
    [[nodiscard]] RingEntryCount cq_entries() const noexcept { return RingEntryCount{maps_.parts_.cq_entries}; }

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
template <typename... Atoms, ::foundation::effects::IsExecCtx Ctx>
    requires CtxFitsIoUringMint<Ctx, Atoms...>
[[nodiscard]] ::foundation::core::Result<Linear<IoUringRing>, ::foundation::os::Errno>
mint_io_uring_ring(Ctx const&) noexcept;

// The door to the setup of a ring.  No object of it exists.  Its member is
// private, and its one friend is mint_io_uring_ring, so a ring comes only
// from that mint, after its gate.
//
// The trailing return type is necessary: fixy/os/CpuPinned.h gives the
// parse reason.
class IoRingDoor final : ::foundation::NoObject<IoRingDoor> {
    template <typename... FriendAtoms, ::foundation::effects::IsExecCtx FriendCtx>
        requires CtxFitsIoUringMint<FriendCtx, FriendAtoms...>
    friend auto mint_io_uring_ring(FriendCtx const&) noexcept
        -> ::foundation::core::Result<Linear<IoUringRing>, ::foundation::os::Errno>;

    // The setup of a ring, in src/fixy/os/Io.cpp.  It makes a ring with
    // SQ_ENTRIES submission entries, CQ_ENTRIES completion entries or the
    // default of the kernel for zero, and the IORING_SETUP_* bits flags.  It
    // maps the submission ring, the completion ring and the submission
    // entries, and it gives only what the kernel gave.  The layout that the
    // kernel gives is outside data, so the door checks it once: each count is
    // not zero, and each field of a ring lies inside the ring.  A layout that
    // fails the check gives eproto.  On an error the parts that it made end,
    // and it gives the error.
    // KEYS are the keys of the calls of the setup and of the end of the ring.
    [[nodiscard]] static ::foundation::core::Result<Linear<IoUringRing>, ::foundation::os::Errno>
    set_up_(detail::RingSetupKeys keys, std::uint32_t sq_entries, std::uint32_t cq_entries,
            std::uint32_t flags) noexcept;
};

template <typename... Atoms, ::foundation::effects::IsExecCtx Ctx>
    requires CtxFitsIoUringMint<Ctx, Atoms...>
[[nodiscard]] ::foundation::core::Result<Linear<IoUringRing>, ::foundation::os::Errno>
mint_io_uring_ring(Ctx const& ctx) noexcept {
    detail::RingSetupKeys const keys{.setup =
                                         ::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::io_uring_setup>(ctx),
                                     .map = ::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::mmap>(ctx),
                                     .unmap = ::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::munmap>(ctx)};
    return IoRingDoor::set_up_(keys, detail::sq_entries_of_v<Atoms...>, detail::cq_entries_of_v<Atoms...>,
                               detail::fold_ring_flags<Atoms...>());
}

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
          ::fixy::os::RightSet DestinationRights, ::foundation::effects::IsExecCtx Ctx>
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
          ::foundation::effects::IsExecCtx Ctx>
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
