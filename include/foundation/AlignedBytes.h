#pragma once

// An owned block of bytes at the alignment Align of its type.  A HeapArray of
// foundation/core/Array.h fixes its alignment in its type too, and holds
// typed elements.  A caller that picks the alignment at run time, such as a
// pool that takes the alignment of a huge page only when it holds at least
// one huge page, holds an AnyAlignedBytes of its least alignment.
//
// Two states
//   UnwrittenBytes<Align, Place>
//                   a block whose bytes hold no value.  It has no view, so no
//                   code reads a byte before its write.  Two doors write each
//                   byte and give the block as an AlignedBytes.  fill(value)
//                   writes value into each byte.  write(writer) lends the
//                   WriteLease of foundation/core/Array.h, which writes the
//                   bytes in order and has no read.  A writer that leaves a
//                   byte with no write, or that gives a byte past the last
//                   one, ends the process
//   AlignedBytes<Align, Place>
//                   a block whose bytes each hold a value.  view() lends them
//                   as a View, and no member gives a raw pointer
//
// Mints
//   mint_aligned_bytes(alloc, bytes)
//                   a new UnwrittenBytes.  No operation writes a byte, so the
//                   mint of a block of many gigabytes writes no page
//   mint_aligned_bytes_zeroed(alloc, bytes)
//                   a new AlignedBytes whose bytes each read zero.  The zeroed
//                   door of foundation/core/Heap.h takes a block of more than
//                   2 MiB from the span source, which writes no byte of fresh
//                   pages.  In a build with a sanitizer, the door writes each
//                   byte of a block at an alignment past 16
//   try_mint_aligned_bytes(alloc, bytes)
//   try_mint_aligned_bytes_zeroed(alloc, bytes)
//                   the try forms of the two mints, for a block that the host
//                   can refuse, such as the pool of a plan of a region of the
//                   Cipher.  Each gives the block, or the AllocError of its
//                   storage (the fallible doors of foundation/alloc/Layout.h),
//                   in place of the end of the process
// The allocation capability comes first, so each allocation shows at its
// call.  The bytes are a BlockBytes<Align> of foundation/alloc/Layout.h: a
// count of 1 to the most bytes of a layout at the alignment, which a door of
// the count checked once at its boundary, or a constant.  So no mint tests
// the count again, and the alignment of the count is the alignment of the
// block.  Each mint thus allocates.  The allocation door of a plain mint ends
// the process when the memory is exhausted, as for mint_heap_array.
//
// Empty block
//   A block has no public default constructor, so each block that a caller
//   holds came from a mint, or is the empty source of a move.  A holder that
//   can hold no block holds an Option of a block.  The emptied state, with no
//   storage, is the empty value of that Option (the emptied niche of
//   foundation/core/Owner.h), so the Option has the two words of the block,
//   and is_some() is the null test of the storage word.
//
// Storage
//   A block takes its bytes rounded up to the alignment, at the alignment: the
//   layout of its count.  Its first byte is the first byte of that storage, so
//   no block holds a byte before it and no read rounds an address.  An
//   alignment is at most 2 MiB, and a larger one stops the build with the text
//   of check_block_alignment of foundation/alloc/Layout.h.  The state holds
//   the storage and the count, and the type gives the alignment and the place of
//   the storage.  The core of the owners gives the storage back with the bytes of
//   its count (foundation/core/Storage.h).  The bytes come from the count with
//   one round-up, so the give of a block builds no layout and tests nothing but
//   the storage.
//
// A block owns its bytes alone.  A move gives them to the target and leaves
// the source empty, and the destructor gives them back to the allocation
// door.
//
// Windows
//   with_mut_windows<T>(std::move(block), windows, body)
//                   the frame door of some windows of a block, as
//                   slice::get_disjoint_mut of Rust (1.86) gives one unique
//                   borrow for each of some indexes.  body gets one ViewMut<T>
//                   for each window, with the brand of the frame, and the door
//                   gives a Record of the Result of body and the block, also
//                   after a refused window.  A window is the offset of its
//                   first byte and its count of bytes (ByteWindow).  The door
//                   checks each window in each build: inside the block, its
//                   first byte aligned for T, a whole count of T, and no byte
//                   shared with a second window.  A window comes from data
//                   outside the code, such as a memory plan, so a refused
//                   window gives a WindowRefusal and not an end of the process.
//                   A call takes at most max_block_windows windows.  Windows
//                   in a rising order take one pass, and only a different
//                   order takes a compare of each pair
//   with_mut_windows<T>(std::move(block), fixed_windows, body)
//                   the same door over a FixedArray of N windows, for a
//                   count that the caller knows at compile time.  body gets N
//                   arguments, one ViewMut<T> for each window, so no array of
//                   views lives in the frame.  The door does the same test
//                   and gives the same refusals in the same order
//   with_mut_windows<T>(std::move(maybe_block), windows, body)
//                   the door of the form of a list over an Option of a block,
//                   for a holder that can hold no block.  An empty Option
//                   lends its windows as a block of no byte, so each window
//                   that holds an element gives outside_block, and the door
//                   gives the Option back
//   with_mut_windows<T>(std::move(bytes), windows, body)
//                   the door of the form of a list over a ViewMut of bytes,
//                   for the body of a different frame door that holds the
//                   owner.  It gives the Result alone
//   keyed.with_mut_windows<T>(windows, body)
//                   the two doors of a KeyedBytes, the holder of a block and
//                   of its own key, with no key
// The block moves into the frame of the door, so the caller holds no name for
// its bytes while body runs.  Thus a body opens no second frame of the block,
// the door takes no key, and two ViewMuts of two frames never share a byte.  A
// second call on the name that the caller moved from finds an empty block, and
// it refuses each window that holds an element.  The move takes two words in
// and two out, and the bytes stay where they are.  So a View of the bytes
// that the caller made before the call stays valid in the body.  A View has no
// brand, so it proves no difference from a window.  The windows of one call do
// not overlap, so two ViewMuts of one call never share a byte either.
//
// Cost of a call
//   The test, the views and the body stand in the frame of the caller.  A type
//   proves these facts, so no call tests them:
//     first byte of the block aligned for T   Align of the block, when it is at
//                                             least the alignment of T.  A
//                                             ViewMut proves none, and one test
//                                             of its first byte stays
//     room for each view                      the capacity N of the windows,
//                                             which the list of the views has too
//     windows that stay as they are           the gate of map_list_copies, so the
//                                             door copies no list of windows
//     start of the elements of a window       TestedWindowDoor, which only the
//                                             lends call, after the test
//   One pass over windows in a rising order proves the rest: one compare of
//   each window with the end before it, then one compare of the last end with the
//   block and one mask over all starts and lengths (has_rising_windows_).  Each
//   other order takes one call out of line.  A memory plan reuses free bytes in
//   any order, so no type of a plan states the order.
//
// The header also holds the fatal exit of a size that no layout holds, which a
// SwissTableBuffer shares, and the size of one huge page.  The alignment of a huge
// page is necessary for the kernel to back a region with huge pages, and not
// sufficient: nothing here advises the kernel.

#include <foundation/Linear.h>
#include <foundation/NoObject.h>
#include <foundation/Platform.h>
#include <foundation/Transfer.h>
#include <foundation/contracts/Pre.h>
#include <foundation/core/Array.h>
#include <foundation/core/Bits.h>
#include <foundation/core/Heap.h>
#include <foundation/core/KeyedMint.h>
#include <foundation/core/List.h>
#include <foundation/core/Owner.h>
#include <foundation/core/Quantity.h>
#include <foundation/core/Region.h>
#include <foundation/core/Report.h>
#include <foundation/core/ScopeMint.h>
#include <foundation/core/Side.h>
#include <foundation/core/Storage.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>
#include <utility>

namespace foundation {

namespace detail {

// The fatal exit of a size that wraps or that no layout holds.  The text names the entry of the
// diagnostic catalog (foundation/diag/Catalog.h) that gives the causes and
// the remediation.  The allocation door of foundation/core/Heap.h has the
// fatal exit of an exhausted memory.
[[noreturn]] CRUCIBLE_COLD inline void allocation_size_overflow_abort_(std::size_t prefix_bytes, std::size_t count,
                                                                       std::size_t element_bytes,
                                                                       std::size_t alignment) noexcept {
    ::foundation::core::fatal("{} prefix bytes and {} elements of {} bytes, rounded to {}, fit in no layout.  The "
                              "catalog entry foundation::diag::AllocationSizeOverflow gives the remediation",
                              prefix_bytes, count, element_bytes, alignment);
}

// The fatal exit of a writer of UnwrittenBytes::write that left bytes with
// no write, or that gave bytes past the last one.
[[noreturn]] CRUCIBLE_COLD inline void refuse_written_bytes_(std::size_t bytes, std::size_t unwritten,
                                                             std::size_t refused) noexcept {
    ::foundation::core::fatal("the writer of an UnwrittenBytes left {} of {} bytes with no write, and gave {} bytes "
                              "past the last one",
                              unwritten, bytes, refused);
}

// The door of the two mints, and the key of the constructors of an
// UnwrittenBytes and of an AlignedBytes.  AlignedBytesDoor is the one friend
// of the key, and only the mints and the write doors of an UnwrittenBytes
// call the door.  The door and the key hold no template, so no explicit
// specialization of a template reaches the key.
struct AlignedBytesDoor;

class [[nodiscard]] AlignedBytesKey final {
    friend struct AlignedBytesDoor;

    constexpr AlignedBytesKey() noexcept {}
    constexpr AlignedBytesKey(AlignedBytesKey const&) noexcept {}

public:
    AlignedBytesKey& operator=(AlignedBytesKey const&) = delete("a key of an AlignedBytes lives for one construction");
};

struct AlignedBytesDoor {
    [[nodiscard]] static constexpr AlignedBytesKey key() noexcept { return AlignedBytesKey{}; }
};

// The bytes that a block of `bytes` bytes takes at the alignment: the count
// rounded up to the alignment.  The caller gives a power of two.  A round up
// that wraps ends the process through the fatal exit of a size that wraps.
// Complexity: O(1).
[[nodiscard]] constexpr std::size_t aligned_block_bytes(std::size_t bytes, std::size_t alignment) noexcept {
    core::Option<std::size_t> rounded = core::align_up(bytes, alignment);
    if (rounded.is_none()) [[unlikely]]
        allocation_size_overflow_abort_(0, bytes, 1, alignment);
    return std::move(rounded).value_or(0);
}

// The alignment of a block: a power of two at which a layout holds one byte
// at least (the slot count of foundation/alloc/Layout.h).
template <std::size_t Align>
concept BlockAlignment = ::foundation::alloc::SlotLayoutShape<std::uint8_t, Align>;

// The door of the allocation door that gives the storage of a block: the
// door whose bytes hold no value, or the door whose bytes read zero.
enum class BlockStorage : std::uint8_t {
    unwritten,
    zeroed
};

}  // namespace detail

namespace core::detail::owner {

// The fields of a block at the alignment Align: the storage from the
// allocation door and the count of bytes, or null and zero when it holds no
// block.  The type gives the alignment.  The two states of a block share the
// fields.
template <std::size_t Align, StoragePlace Place>
    requires ::foundation::detail::BlockAlignment<Align>
struct AlignedBytesState {
    static_assert(::foundation::alloc::check_block_alignment<Align>());

    using owner_state_mark = OwnerStateMark;
    // The storage of a block: each of its four takes and its give read these facts
    // (the facts of foundation/core/Storage.h).
    using facts = BoundedCount<std::uint8_t, Align, Place>;

    std::uint8_t* storage = nullptr;
    std::size_t bytes = 0;

    [[nodiscard]] static constexpr AlignedBytesState emptied(AlignedBytesState const& /*state*/) noexcept {
        return AlignedBytesState{};
    }

    // The emptied state, and only it, holds no storage, because each mint
    // takes storage from the allocation door (the emptied niche of
    // foundation/core/Owner.h).  So an Option of a block holds the block
    // alone, and is_some() is the null test of the storage word.
    [[nodiscard]] static constexpr bool is_emptied(AlignedBytesState const& state) noexcept {
        return state.storage == nullptr;
    }

    // The storage of a block of the count, from the door of the kind (the
    // storage).  The count holds the facts of a layout, so the layout of its
    // storage needs no check.  The take and the give of a block are
    // always inline (foundation/core/Owner.h).  Complexity: one allocation.
    [[nodiscard]] CRUCIBLE_INLINE static AlignedBytesState allocated(PlaceRight<Place> const& right,
                                                                     ::foundation::alloc::BlockBytes<Align> bytes,
                                                                     ::foundation::detail::BlockStorage kind) noexcept {
        std::uint8_t* const taken = kind == ::foundation::detail::BlockStorage::zeroed
                                      ? take_zeroed_storage_<facts>(right, bytes)
                                      : take_storage_<facts>(right, bytes);
        return AlignedBytesState{taken, bytes.raw()};
    }

    // The block of the owner (the blocks of an owner of
    // foundation/core/Storage.h).  The count is the bytes that the mint asked
    // for, and the give rounds it up to the alignment.
    [[nodiscard]] static constexpr HeldBlock<facts> block_of(AlignedBytesState const& state) noexcept {
        return HeldBlock<facts>{state.storage, ElementCount{state.bytes}};
    }
    [[nodiscard]] static constexpr AlignedBytesState with_block(AlignedBytesState const& /*state*/,
                                                                HeldBlock<facts> block) noexcept {
        return AlignedBytesState{block.first, block.count.raw()};
    }
};

// The fields of a block of the count, with the storage from the door of the
// kind that can fail, or the AllocError of the door (the fallible doors of
// foundation/alloc/Layout.h).  The storage of a count holds the facts of a
// layout, so the door gets no request past kMaxBlockBytes, and each refusal
// comes from the allocator.  A free function, so the state stays a plain
// aggregate with no door of its own.  Complexity: one allocation.
template <std::size_t Align, StoragePlace Place>
[[nodiscard]] CRUCIBLE_INLINE Result<AlignedBytesState<Align, Place>, ::foundation::alloc::AllocError>
try_allocate_block_state_(PlaceRight<Place> const& right, ::foundation::alloc::BlockBytes<Align> bytes,
                          ::foundation::detail::BlockStorage kind) noexcept {
    using State = AlignedBytesState<Align, Place>;
    using Facts = typename State::facts;
    using Taken = Result<State, ::foundation::alloc::AllocError>;
    StorageTake<Facts> taken = kind == ::foundation::detail::BlockStorage::zeroed
                                 ? try_take_zeroed_storage_<Facts>(right, bytes)
                                 : try_take_storage_<Facts>(right, bytes);
    CRUCIBLE_TRY(storage, std::move(taken));
    return Taken{State{storage, bytes.raw()}};
}

// The fields of a block whose mint picked its alignment at run time: the storage,
// the count of bytes, and that count rounded up to the alignment of the mint.  The
// release door of foundation/core/Heap.h names the size class of the storage by the
// rounded count alone, so the fields hold that count and no alignment.  Align is the
// least alignment of the block.  The rounded count is a whole count of Align, so the
// round-up of the give to Align changes nothing.
template <std::size_t Align>
    requires ::foundation::detail::BlockAlignment<Align>
struct RoundedBytesState {
    using owner_state_mark = OwnerStateMark;
    using facts = BoundedCount<std::uint8_t, Align, Alloc>;

    std::uint8_t* storage = nullptr;
    std::size_t bytes = 0;
    std::size_t rounded_bytes = 0;

    [[nodiscard]] static constexpr RoundedBytesState emptied(RoundedBytesState const& /*state*/) noexcept {
        return RoundedBytesState{};
    }

    // The block of the owner (the blocks of an owner of foundation/core/Storage.h).
    [[nodiscard]] static constexpr HeldBlock<facts> block_of(RoundedBytesState const& state) noexcept {
        return HeldBlock<facts>{state.storage, ElementCount{state.rounded_bytes}};
    }
    [[nodiscard]] static constexpr RoundedBytesState with_block(RoundedBytesState const& state,
                                                                HeldBlock<facts> block) noexcept {
        return RoundedBytesState{block.first, state.bytes, block.count.raw()};
    }
};

}  // namespace core::detail::owner

// The owner of a block of a run-time alignment (the definition below).
// AlignedBytes names it as a friend, so this declaration stands before the block.
template <std::size_t Align, core::OwnerPlace Place = core::Alloc>
    requires detail::BlockAlignment<Align> && std::same_as<core::detail::block_place_t<Place>, core::Alloc>
class AnyAlignedBytes;

// A block at the alignment Align whose bytes each hold a value.  The core of
// foundation/core/Owner.h gives the moves and the end of a block.  Place is the type of
// the token of the block, or the word of a member that tells when the block ends (the
// owner of a member of foundation/core/Storage.h).
// sendable{}: a move-only owner of bytes that the free of the process takes from each thread (its check file).
template <std::size_t Align, core::OwnerPlace Place = core::Alloc>
    requires detail::BlockAlignment<Align>
class [[nodiscard]][[= ::foundation::transfer::sendable{}]][[= core::keeps_storage_in_move{}]] AlignedBytes final
    : public core::OwnerCore<core::detail::owner::AlignedBytesState<Align, core::detail::block_place_t<Place>>,
                             AlignedBytes<Align, Place>> {
    using State = core::detail::owner::AlignedBytesState<Align, core::detail::block_place_t<Place>>;
    using Core = core::OwnerCore<State, AlignedBytes<Align, Place>>;
    using Core::run_key_;
    using Core::state_;

    // The owner of a run-time alignment takes the fields out of a block.
    template <std::size_t Least, core::OwnerPlace End>
        requires detail::BlockAlignment<Least> && std::same_as<core::detail::block_place_t<End>, core::Alloc>
    friend class AnyAlignedBytes;

    // The first byte of the block, which is the first byte of its storage, or
    // null for the empty block (the storage).  Complexity: O(1).
    [[nodiscard]] std::uint8_t* first_() const noexcept { return state_.storage; }

public:
    // The alignment of the first byte of each block of the type.
    [[nodiscard]] static constexpr std::size_t alignment() noexcept { return Align; }

    // The empty value of an Option of a block: no byte and no storage, with
    // the key that only the storage of an Option builds (the emptied niche of
    // foundation/core/Owner.h).  The block has no public default
    // constructor, so a caller holds an empty block only after a move.
    constexpr explicit AlignedBytes(core::emptied_key<AlignedBytes> const& /*key*/) noexcept {}

    // True when the block holds no storage: the empty value of an Option of
    // a block, with the key that only the storage of an Option builds.  The
    // test is the statement of the state on the state of this block.
    [[nodiscard]] constexpr bool is_emptied(core::emptied_key<AlignedBytes> const& /*key*/) const noexcept {
        return State::is_emptied(state_);
    }

    // The block of the fields, with the key that only AlignedBytesDoor
    // builds.  The caller gives fields whose bytes each hold a value: fields
    // of the zeroed door, or fields whose bytes a door of an UnwrittenBytes
    // wrote.  The constructor is always inline, as the constructor of an
    // UnwrittenBytes is.
    CRUCIBLE_INLINE AlignedBytes(detail::AlignedBytesKey const& /*key*/, State const& state) noexcept : Core{state} {}

    AlignedBytes(AlignedBytes const&) =
        delete("an AlignedBytes owns its block alone: a copy would give it back two times");
    AlignedBytes& operator=(AlignedBytes const&) =
        delete("an AlignedBytes owns its block alone: a copy would give it back two times");

    // The assignment gives the block of this owner back after it takes the
    // block of other.  The moves and the end are always inline, as those of
    // the core are (foundation/core/Owner.h).
    CRUCIBLE_INLINE AlignedBytes(AlignedBytes&&) noexcept
        requires(!core::StayingPlace<Place>)
    = default;
    CRUCIBLE_INLINE AlignedBytes& operator=(AlignedBytes&&) noexcept
        requires(!core::StayingPlace<Place>)
    = default;
    CRUCIBLE_INLINE constexpr ~AlignedBytes() = default;
    CRUCIBLE_OWNER_OF_A_MEMBER(AlignedBytes, AlignedBytes<Align, End>);

    // The end of the block and reset() are constexpr, so a class with an
    // empty Option of a block stays a literal type.  No constant evaluation
    // allocates, so none reaches the allocation door.  reset() gives the
    // block back and leaves the empty block, and the block is empty before
    // the release starts.  A block with the word WithHolder has no reset(), because it
    // ends with its holder alone.
    constexpr void reset() noexcept
        requires(!std::same_as<Place, core::WithHolder>)
    {
        this->reset_();
    }

    // The count of bytes that the mint asked for, without the round up.
    [[nodiscard]] std::size_t size() const noexcept { return state_.bytes; }

    // The View of the bytes.  It borrows this block.  The first byte is not
    // null for each count above zero, and the allocation door gives no block
    // of more than __PTRDIFF_MAX__ bytes, so the View comes through the key of
    // an owner on the core, with no check.
    [[nodiscard]] core::View<std::uint8_t> view() & noexcept {
        return core::View<std::uint8_t>{run_key_(), first_(), state_.bytes};
    }
    [[nodiscard]] core::View<std::uint8_t const> view() const& noexcept {
        return core::View<std::uint8_t const>{run_key_(), first_(), state_.bytes};
    }
    void
    view() && = delete("a view of a temporary AlignedBytes points into a block that the full expression gives back");
    void view() const&& =
        delete("a view of a temporary AlignedBytes points into a block that the full expression gives back");

    // The run of the bytes for a frame door of the base: a View that writes them.
    // The key of a frame keeps each caller outside the base out.  A block states no
    // lend_frame_run_, so the free door with_mut takes no block (LendsFrameRun of
    // foundation/core/Array.h): with_mut_windows is the door of a moved block.
    [[nodiscard]] friend core::View<std::uint8_t> frame_run_(core::detail::FrameKey const& /*key*/,
                                                             AlignedBytes& block) noexcept {
        return block.view();
    }
};

namespace detail {

// True when the first page of the storage stands on the memory node of the calling thread, by
// the two nodes that the kernel tells at the call (src/foundation/AlignedBytes.cpp).
[[nodiscard]] bool is_near_storage_(core::View<std::uint8_t const> storage) noexcept;

// Writes zero over the old bytes of a block that takes another content, with the stores that
// the allocator takes for the old bytes of a span (src/foundation/AlignedBytes.cpp).  So a
// clear here costs what the clear of a new block costs.  Complexity: O(bytes).
void clear_old_content_(core::View<std::uint8_t> bytes) noexcept;

}  // namespace detail

// A block at the alignment Align or at a larger one, which its mint picked at run
// time, or no block.
//
// A block at 2 MiB also has the alignment 256, but it cannot become an
// AlignedBytes<256>.  The bytes of a block round up to the alignment of its mint, and
// the rounded count names the size class at the free.  So this owner keeps the
// rounded count beside the block, and its type states the least alignment.
//
// The bytes stand in the allocation of the block, so a move leaves each of them at
// its address.  A moved owner holds no byte.
//
// The owner holds the words of the block and no AlignedBytes.  The quarantine plugin
// follows a borrow of a block only into an owner that holds the block, so it takes a
// borrow of the AlignedBytes as ended when this owner takes the block.  A caller thus
// makes this owner first and then takes the borrow, as the pool does for its pair.
// sendable{}: a move-only owner of bytes that the free of the process takes from each thread (its check file).
template <std::size_t Align, core::OwnerPlace Place>
    requires detail::BlockAlignment<Align> && std::same_as<core::detail::block_place_t<Place>, core::Alloc>
class [[nodiscard]][[= ::foundation::transfer::sendable{}]][[= core::keeps_storage_in_move{}]] AnyAlignedBytes final
    : public core::OwnerCore<core::detail::owner::RoundedBytesState<Align>, AnyAlignedBytes<Align, Place>> {
    using State = core::detail::owner::RoundedBytesState<Align>;
    using Core = core::OwnerCore<State, AnyAlignedBytes<Align, Place>>;
    using Core::run_key_;
    using Core::state_;

    // The fields of a block at the alignment of its type.
    template <std::size_t BlockAlign>
    [[nodiscard]] CRUCIBLE_INLINE static State
    fields_of_(core::detail::owner::AlignedBytesState<BlockAlign, core::Alloc> const& given) noexcept {
        using Facts = typename core::detail::owner::AlignedBytesState<BlockAlign, core::Alloc>::facts;
        return State{given.storage, given.bytes, Facts::bytes_of(core::ElementCount{given.bytes}).raw()};
    }

public:
    // No block.
    AnyAlignedBytes() noexcept = default;

    // The block at an alignment that is at least Align.
    template <std::size_t BlockAlign>
        requires(BlockAlign >= Align)
    CRUCIBLE_INLINE explicit AnyAlignedBytes(AlignedBytes<BlockAlign> block) noexcept
        : Core{fields_of_<BlockAlign>(block.take_state_())} {}

    // The core of foundation/core/Owner.h gives the moves of a block.
    CRUCIBLE_INLINE AnyAlignedBytes(AnyAlignedBytes&&) noexcept
        requires(!core::StayingPlace<Place>)
    = default;
    CRUCIBLE_INLINE AnyAlignedBytes& operator=(AnyAlignedBytes&&) noexcept
        requires(!core::StayingPlace<Place>)
    = default;
    CRUCIBLE_INLINE constexpr ~AnyAlignedBytes() = default;
    AnyAlignedBytes(AnyAlignedBytes const&) =
        delete("an AnyAlignedBytes owns its block alone: a copy would give it back two times");
    AnyAlignedBytes& operator=(AnyAlignedBytes const&) =
        delete("an AnyAlignedBytes owns its block alone: a copy would give it back two times");
    CRUCIBLE_OWNER_OF_A_MEMBER(AnyAlignedBytes, AnyAlignedBytes<Align, End>);

    // The least alignment of the first byte of each block of the type.
    [[nodiscard]] static constexpr std::size_t alignment() noexcept { return Align; }

    // The View of the bytes, or of no byte for no block, as for an AlignedBytes: a
    // holder that is not const writes through it.  Complexity: O(1).
    [[nodiscard]] core::View<std::uint8_t> view() & noexcept {
        return core::View<std::uint8_t>{run_key_(), state_.storage, state_.bytes};
    }
    [[nodiscard]] core::View<std::uint8_t const> view() const& noexcept {
        return core::View<std::uint8_t const>{run_key_(), state_.storage, state_.bytes};
    }
    void
    view() && = delete("a view of a temporary AnyAlignedBytes points into a block that the full expression gives back");
    void view() const&& =
        delete("a view of a temporary AnyAlignedBytes points into a block that the full expression gives back");

    // The bytes of the storage: the count of the mint of the block, rounded up to its alignment.
    [[nodiscard]] constexpr core::ByteCount storage_bytes() const noexcept {
        return core::ByteCount{state_.rounded_bytes};
    }

    // The block with another count, in the same storage.  The bytes below the two counts stay.
    // A shorter count hides the bytes past it.  A longer one gives zero in each byte past the
    // old count, and never a byte that the storage still holds there.  A count past the storage
    // ends the process.  Complexity: O(1), and the clear of the bytes that a longer count adds.
    [[nodiscard]] AnyAlignedBytes recounted(core::ByteCount bytes) && noexcept {
        if (bytes.raw() > state_.rounded_bytes) [[unlikely]]
            core::fatal("a recounted block takes at most the bytes of its storage");
        std::size_t const before = state_.bytes;
        state_.bytes = bytes.raw();
        if (bytes.raw() > before) {
            detail::clear_old_content_(
                view().window(before, bytes.raw() - before).expect("the old count is below the longer one"));
        }
        return std::move(*this);
    }

    // True when the first page of the block stands on the memory node of the calling thread.  The
    // answer is a fact of one page and of the moment of the call.  It is false when the kernel
    // does not tell one of the two nodes, as for a page with no frame.  Complexity: two calls of
    // the kernel.
    [[nodiscard]] bool is_on_near_node() const noexcept { return detail::is_near_storage_(view()); }

    // True when the first byte is on the alignment Wanted.  Storage of no byte has none.
    template <std::size_t Wanted>
        requires detail::BlockAlignment<Wanted>
    [[nodiscard]] bool is_aligned() const noexcept {
        return state_.storage != nullptr && (__builtin_bit_cast(std::uintptr_t, state_.storage) & (Wanted - 1)) == 0;
    }

    // The run of the bytes for a frame door of the base, as for an AlignedBytes.
    [[nodiscard]] friend core::View<std::uint8_t> frame_run_(core::detail::FrameKey const& /*key*/,
                                                             AnyAlignedBytes& block) noexcept {
        return block.view();
    }
};

// A block whose bytes hold no value.  It has no view and no read, so no code
// reads a byte before its write.  The core of foundation/core/Owner.h gives
// the moves and the end of a block.
// sendable{}: a move-only owner of bytes that the free of the process takes from each thread (its check file).
template <std::size_t Align, core::StoragePlace Place = core::Alloc>
    requires detail::BlockAlignment<Align>
class [[nodiscard]][[= ::foundation::transfer::sendable{}]] UnwrittenBytes final
    : public core::OwnerCore<core::detail::owner::AlignedBytesState<Align, Place>, UnwrittenBytes<Align, Place>> {
    using State = core::detail::owner::AlignedBytesState<Align, Place>;
    using Core = core::OwnerCore<State, UnwrittenBytes<Align, Place>>;
    using Core::run_key_;
    using Core::state_;

    // The View of the count bytes from the first byte of the block of the
    // fields, for a door that writes each byte (the storage).  The View is no
    // part of the surface, so no read reaches a byte with no value.
    // Complexity: O(1).
    [[nodiscard]] static core::View<std::uint8_t> written_run_(State const& given) noexcept {
        return core::View<std::uint8_t>{run_key_(), given.storage, given.bytes};
    }

    // The write of an emptied block, which holds no byte: writer gets a lease
    // of no element, and a byte that it gives ends the process, as for each
    // block.  The function is cold and out of line, so the null first byte of
    // its lease stays off the path of each other write.  On a shared path GCC
    // at -O3 reads a write of the lease as a write into the address zero.
    template <class Writer>
    [[nodiscard]] CRUCIBLE_COLD static AlignedBytes<Align, Place> write_no_byte_(Writer& writer,
                                                                                 State const& given) noexcept {
        core::WriteLease<std::uint8_t> lease{core::detail::HeapArrayDoor::key(), nullptr, 0};
        ::foundation::linear::call_lent(writer, lease);
        if (lease.refused() != 0) [[unlikely]] {
            detail::refuse_written_bytes_(0, 0, lease.refused());
        }
        return AlignedBytes<Align, Place>{detail::AlignedBytesDoor::key(), given};
    }

public:
    // The alignment of the first byte of each block of the type.
    [[nodiscard]] static constexpr std::size_t alignment() noexcept { return Align; }

    // The empty value of an Option of a block and its test, as for an
    // AlignedBytes.
    constexpr explicit UnwrittenBytes(core::emptied_key<UnwrittenBytes> const& /*key*/) noexcept {}
    [[nodiscard]] constexpr bool is_emptied(core::emptied_key<UnwrittenBytes> const& /*key*/) const noexcept {
        return State::is_emptied(state_);
    }

    // A block of the count, with the key that only AlignedBytesDoor builds.
    // The bytes start their lifetime with no value and with no write.  The
    // constructor is always inline, as the moves are.  A constructor out of
    // line writes the two fields to memory one word at a time, and a caller
    // that reads them with one 16-byte load waits for a store forward that
    // cannot occur (the copy of a state of foundation/core/Owner.h).
    // Complexity: one allocation.
    CRUCIBLE_INLINE UnwrittenBytes(detail::AlignedBytesKey const& /*key*/, core::detail::PlaceRight<Place> const& right,
                                   ::foundation::alloc::BlockBytes<Align> bytes) noexcept
        : Core{State::allocated(right, bytes, detail::BlockStorage::unwritten)} {}

    // The block of the fields of the unwritten door, with the key that only
    // AlignedBytesDoor builds.  The try mint gives the fields that the door
    // that can fail took.  The constructor is always inline, as the other
    // constructor is.
    CRUCIBLE_INLINE UnwrittenBytes(detail::AlignedBytesKey const& /*key*/, State const& state) noexcept : Core{state} {}

    UnwrittenBytes(UnwrittenBytes const&) =
        delete("an UnwrittenBytes owns its block alone: a copy would give it back two times");
    UnwrittenBytes& operator=(UnwrittenBytes const&) =
        delete("an UnwrittenBytes owns its block alone: a copy would give it back two times");
    // The moves and the end are always inline, as those of the core are.
    CRUCIBLE_INLINE UnwrittenBytes(UnwrittenBytes&&) noexcept = default;
    CRUCIBLE_INLINE UnwrittenBytes& operator=(UnwrittenBytes&&) noexcept = default;
    CRUCIBLE_INLINE constexpr ~UnwrittenBytes() = default;

    // The count of bytes that the mint asked for, without the round up.
    [[nodiscard]] std::size_t size() const noexcept { return state_.bytes; }

    // Writes value into each byte, and gives the block as an AlignedBytes.
    // This block is then empty.  The local state of fill and of write is not
    // const, so it stays in registers (the copy of a state of
    // foundation/core/Owner.h).  Complexity: O(size()).
    [[nodiscard]] AlignedBytes<Align, Place> fill(std::uint8_t value) && noexcept {
        State given = this->take_state_();
        core::fill(written_run_(given), value);
        return AlignedBytes<Align, Place>{detail::AlignedBytesDoor::key(), given};
    }

    // writer(lease) writes each byte in order through a WriteLease, which has
    // no read, and the block then comes back as an AlignedBytes.  This block
    // is then empty.  A writer that leaves a byte with no write, or that gives
    // a byte past the last one, ends the process, and the AlignedBytes then
    // never exists.  The writer holds no linear value by value
    // (HoldsNoLinearValue of foundation/Linear.h): the door calls it and ends
    // it, and a call is no consume.  The lease is a local of the door, so the
    // writer stores no borrow outside the call (StoresNoBorrowOutside of
    // foundation/core/CaptureStore.h).  Complexity: the writes of the writer.
    template <class Writer>
        requires ::foundation::linear::LentNothrowCall<Writer&, core::WriteLease<std::uint8_t>&>
              && ::foundation::linear::HoldsNoLinearValue<Writer> && core::StoresNoBorrowOutside<Writer>
    [[nodiscard]] AlignedBytes<Align, Place> write(Writer writer) && noexcept {
        State given = this->take_state_();
        if (given.storage == nullptr) [[unlikely]] {
            return write_no_byte_(writer, given);
        }
        core::View<std::uint8_t> const run = written_run_(given);
        core::WriteLease<std::uint8_t> lease{core::detail::HeapArrayDoor::key(),
                                             first_of_(core::detail::BaseLayerRead{}, run), given.bytes};
        ::foundation::linear::call_lent(writer, lease);
        if (lease.remaining() != 0 || lease.refused() != 0) [[unlikely]] {
            detail::refuse_written_bytes_(given.bytes, lease.remaining(), lease.refused());
        }
        return AlignedBytes<Align, Place>{detail::AlignedBytesDoor::key(), given};
    }

    // A writer that holds a linear value by value binds to this overload, so
    // the refusal gives its reason.  The overload tests no call, as the twin
    // of call_lent does.
    template <class Writer>
        requires(!::foundation::linear::HoldsNoLinearValue<Writer>)
    void write(Writer writer) && = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);

    // A writer that can store a borrow outside the call binds to this
    // overload, so the refusal gives its reason.
    template <class Writer>
        requires ::foundation::linear::LentCall<Writer&, core::WriteLease<std::uint8_t>&>
                  && ::foundation::linear::HoldsNoLinearValue<Writer> && (!core::StoresNoBorrowOutside<Writer>)
    void write(Writer writer) && = delete(CRUCIBLE_STORING_BODY_REFUSAL);

    // A named block stays with the caller, so a door that gives it away
    // takes an rvalue.  A read of the bytes before a write has no door.
    void fill(std::uint8_t value) & = delete("fill gives the block away as an AlignedBytes: fill std::move(block)");
    template <class Writer>
    void write(Writer writer) & = delete("write gives the block away as an AlignedBytes: write std::move(block)");
    void view() const = delete("the bytes of an UnwrittenBytes hold no value: fill or write them first, or take the "
                               "block from mint_aligned_bytes_zeroed");
};

// The gate of the mints: the token of a place of storage, and no other tag
// (StoragePlace of foundation/core/Storage.h).
template <class Marker>
concept CanMintAlignedBytes = core::StoragePlace<Marker>;

// A block of the count, in new storage of the allocation door, whose bytes
// hold no value.  The allocation capability comes first, so each allocation
// shows at its call, and the count gives the alignment of the block.  The
// count holds the facts of a layout, so the mint tests nothing.  The two
// mints are always inline, as the constructors are, so the fields of the
// block reach the caller in registers.  Complexity: one allocation, and no
// write of a byte.
template <class Marker, std::size_t Align>
    requires CanMintAlignedBytes<Marker>
[[nodiscard]] CRUCIBLE_INLINE UnwrittenBytes<Align, Marker>
mint_aligned_bytes(Marker allocation, ::foundation::alloc::BlockBytes<Align> bytes) noexcept {
    return UnwrittenBytes<Align, Marker>{detail::AlignedBytesDoor::key(), allocation, bytes};
}

// A block of the count, in new storage of the zeroed allocation door, whose
// bytes each read zero.  Complexity: one allocation, and no write of a block
// that comes from fresh pages of the kernel (the mints).
template <class Marker, std::size_t Align>
    requires CanMintAlignedBytes<Marker>
[[nodiscard]] CRUCIBLE_INLINE AlignedBytes<Align, Marker>
mint_aligned_bytes_zeroed(Marker allocation, ::foundation::alloc::BlockBytes<Align> bytes) noexcept {
    using State = core::detail::owner::AlignedBytesState<Align, Marker>;
    return AlignedBytes<Align, Marker>{detail::AlignedBytesDoor::key(),
                                       State::allocated(allocation, bytes, detail::BlockStorage::zeroed)};
}

// The try form of mint_aligned_bytes, for a block that the host can refuse:
// the block, or the AllocError of its storage (the fallible doors of
// foundation/alloc/Layout.h).  A number of bytes from outside the program
// becomes a count through BlockBytes::check at its boundary, so each refusal
// here comes from the allocator.  Complexity: one allocation, and no write of
// a byte.
template <class Marker, std::size_t Align>
    requires CanMintAlignedBytes<Marker>
[[nodiscard]] CRUCIBLE_INLINE core::Result<UnwrittenBytes<Align, Marker>, ::foundation::alloc::AllocError>
try_mint_aligned_bytes(Marker allocation, ::foundation::alloc::BlockBytes<Align> bytes) noexcept {
    CRUCIBLE_TRY(state, (core::detail::owner::try_allocate_block_state_<Align, Marker>(
                            allocation, bytes, detail::BlockStorage::unwritten)));
    return core::Result<UnwrittenBytes<Align, Marker>, ::foundation::alloc::AllocError>{
        UnwrittenBytes<Align, Marker>{detail::AlignedBytesDoor::key(), state}};
}

// The try form of mint_aligned_bytes_zeroed, as try_mint_aligned_bytes is the
// try form of mint_aligned_bytes.  Complexity: one allocation, and no write of
// a block that comes from fresh pages of the kernel (the mints).
template <class Marker, std::size_t Align>
    requires CanMintAlignedBytes<Marker>
[[nodiscard]] CRUCIBLE_INLINE core::Result<AlignedBytes<Align, Marker>, ::foundation::alloc::AllocError>
try_mint_aligned_bytes_zeroed(Marker allocation, ::foundation::alloc::BlockBytes<Align> bytes) noexcept {
    CRUCIBLE_TRY(state, (core::detail::owner::try_allocate_block_state_<Align, Marker>(allocation, bytes,
                                                                                       detail::BlockStorage::zeroed)));
    return core::Result<AlignedBytes<Align, Marker>, ::foundation::alloc::AllocError>{
        AlignedBytes<Align, Marker>{detail::AlignedBytesDoor::key(), state}};
}

// ── The windows of a block ─────────────────────────────────────────────────

namespace core::side {

// The two roles of the values of a ByteWindow: the offset of its first byte
// in its block, and its count of bytes.
struct WindowStart final {};
struct WindowLength final {};

}  // namespace core::side

// A window of a block: the offset of its first byte and its count of bytes.
// The two values have one type, so each comes in its role, and no call can
// swap them.
class ByteWindow final {
public:
    constexpr ByteWindow(core::Side<core::side::WindowStart, core::ByteCount> start,
                         core::Side<core::side::WindowLength, core::ByteCount> length) noexcept
        : start_{start.value()}, length_{length.value()} {}

    [[nodiscard]] constexpr core::ByteCount start() const noexcept { return start_; }
    [[nodiscard]] constexpr core::ByteCount length() const noexcept { return length_; }

private:
    core::ByteCount start_{std::size_t{0}};
    core::ByteCount length_{std::size_t{0}};
};

// Why with_mut_windows refused its windows.
enum class WindowRefusal : std::uint8_t {
    outside_block,  // a window ends past the last byte of the block
    misaligned,  // the first byte of a window is not aligned for the element
    partial_element,  // the count of bytes of a window holds no whole count of elements
    overlap,  // two windows share a byte
};

// The most windows of one call of with_mut_windows.  For windows in no rising
// order, the check of overlap compares each pair: at most 28 compares, which
// costs less than a sort for the outputs of one op.
inline constexpr std::size_t max_block_windows = 8;

namespace detail {

// What a door of windows that holds its owner gives back: the Result of the
// value of the body (body_value_t of foundation/core/Choice.h) or the
// refusal, and the owner.
template <class Given, class Owner>
using window_frame_return_t = core::Record<core::Result<core::body_value_t<Given>, WindowRefusal>, Owner>;

// True when the two windows share a byte.  A window of no byte shares none.
// Each window is inside its block, so no end wraps.
[[nodiscard]] constexpr bool windows_overlap_(ByteWindow const& first, ByteWindow const& second) noexcept {
    std::size_t const first_start = first.start().raw();
    std::size_t const second_start = second.start().raw();
    std::size_t const first_end = first_start + first.length().raw();
    std::size_t const second_end = second_start + second.length().raw();
    return first_start < first_end && second_start < second_end && first_start < second_end && second_start < first_end;
}

// The result of a body of a frame of the windows of the form of a list.
template <class Body, class T, class Fresh, std::size_t N>
using listed_body_result_t = ::foundation::linear::lent_result_t<Body&&, core::FixedList<core::ViewMut<T, Fresh>, N>&>;

// The type of the argument of a body of the static form at a position: one
// ViewMut for each window.
template <class View, std::size_t Position>
using window_argument_t = View;

// True when body takes one View for each of N positions, with no exception.
// The gates of the door read only a concept and an alias, so no unit can
// specialize a template that changes what they admit.
template <class Body, class View, std::size_t N>
concept WindowBody = []<std::size_t... Positions>(std::index_sequence<Positions...> /*positions*/) consteval {
    return ::foundation::linear::LentNothrowCall<Body, window_argument_t<View, Positions>...>;
}(std::make_index_sequence<N>{});

// The result of a body that takes one View for each of N positions.
template <class Body, class View, std::size_t N>
using window_body_result_t =
    typename decltype([]<std::size_t... Positions>(std::index_sequence<Positions...> /*positions*/) consteval {
        return std::type_identity<::foundation::linear::lent_result_t<Body, window_argument_t<View, Positions>...>>{};
    }(std::make_index_sequence<N>{}))::type;

// The lends of the two forms of the windows (the definitions below).
// TestedWindowDoor names them as friends, so these declarations stand before the
// door.
template <class T, class Fresh, std::size_t BlockAlign, std::size_t N, class Body>
[[nodiscard]] CRUCIBLE_INLINE core::Result<core::body_value_t<listed_body_result_t<Body, T, Fresh, N>>, WindowRefusal>
lend_listed_windows_(core::detail::FrameKey const& key, core::View<std::uint8_t> bytes,
                     core::FixedList<ByteWindow, N> const& windows, Body&& body) noexcept;
template <class T, class Fresh, std::size_t BlockAlign, std::size_t N, class Body>
[[nodiscard]]
CRUCIBLE_INLINE core::Result<core::body_value_t<window_body_result_t<Body, core::ViewMut<T, Fresh>, N>>, WindowRefusal>
lend_fixed_windows_(core::detail::FrameKey const& key, core::View<std::uint8_t> bytes,
                    core::FixedArray<ByteWindow, N> const& windows, Body&& body) noexcept;

}  // namespace detail

// A block that holds its own key and opens the frames of its windows in place
// (the definition below).  AlignedBytesFrameKeyDoor names it as a friend, so
// this declaration stands before the door.
template <class Brand, std::size_t Align, core::StoragePlace Place = core::Alloc>
    requires core::IsKeyBrand<Brand> && detail::BlockAlignment<Align>
class KeyedBytes;

namespace detail {

// The body of a keyed frame of the windows of the form of a list: the body
// of the door of a block, which reaches no key of the brand (the gate).
template <class Body, class T, class Brand, class Fresh, std::size_t N>
concept KeyedListedWindowBody =
    ::foundation::linear::LentNothrowCall<Body&&, core::FixedList<core::ViewMut<T, Fresh>, N>&>
    && core::FrameResult<listed_body_result_t<Body, T, Fresh, N>, Fresh> && core::ReachesNoLoanKey<Body, Brand>
    && ::foundation::linear::HoldsNoLinearValue<Body> && core::StoresNoBorrowOutside<Body>;

// The body of a keyed frame of a static count of windows.
template <class Body, class T, class Brand, class Fresh, std::size_t N>
concept KeyedFixedWindowBody = WindowBody<Body&&, core::ViewMut<T, Fresh>, N>
                            && core::FrameResult<window_body_result_t<Body&&, core::ViewMut<T, Fresh>, N>, Fresh>
                            && core::ReachesNoLoanKey<Body, Brand> && ::foundation::linear::HoldsNoLinearValue<Body>
                            && core::StoresNoBorrowOutside<Body>;

// The element of the windows of a keyed frame, as the element of the windows
// of a block (the windows).
template <class T, std::size_t N>
concept KeyedWindowElement =
    (N <= max_block_windows) && core::UniqueTarget<T> && lifetime::ImplicitLifetimeThroughout<T> && core::BitValid<T>;

// The result of a frame door of the windows of a block, for windows of the
// form of a list and for a static count of windows.
template <class Body, class T, class Brand, std::size_t N, std::size_t Align, core::StoragePlace Place>
using listed_window_return_t =
    window_frame_return_t<::foundation::linear::lent_result_t<Body&&, core::FixedList<core::ViewMut<T, Brand>, N>&>,
                          AlignedBytes<Align, Place>>;
template <class Body, class T, class Brand, std::size_t N, std::size_t Align, core::StoragePlace Place>
using fixed_window_return_t =
    window_frame_return_t<window_body_result_t<Body&&, core::ViewMut<T, Brand>, N>, AlignedBytes<Align, Place>>;
template <class Body, class T, class Brand, std::size_t N, std::size_t Align, core::StoragePlace Place>
using held_window_return_t =
    window_frame_return_t<::foundation::linear::lent_result_t<Body&&, core::FixedList<core::ViewMut<T, Brand>, N>&>,
                          core::Option<AlignedBytes<Align, Place>>>;

// The result of the frame door of the windows of a ViewMut of bytes, which
// holds no owner: the Result alone.
template <class Body, class T, class Brand, std::size_t N>
using lent_window_return_t = core::Result<core::body_value_t<listed_body_result_t<Body, T, Brand, N>>, WindowRefusal>;

}  // namespace detail

// The frame doors of the windows of a block (the definitions below).
// AlignedBytesFrameKeyDoor names them as friends, so these declarations stand
// before the door, and the default argument of the brand belongs to them.
//
// The element of a window has one writer (UniqueTarget), a lifetime that
// starts over bytes, and a value for each bit pattern of its bytes (BitValid
// of foundation/core/Scalar.h).  The bytes of a block hold the values that
// fill or write gave them, and no T wrote them, so a bool or a closed
// enumeration there would hold a value that its type does not have.
template <class T, class... Refused, std::size_t N, class Body, std::size_t Align, core::StoragePlace Place,
          ::foundation::brand::IsBrand Fresh = CRUCIBLE_SCOPE_BRAND>
    requires(sizeof...(Refused) == 0) && (N <= max_block_windows)
         && core::UniqueTarget<T> && lifetime::ImplicitLifetimeThroughout<T> && core::BitValid<T>
         && ::foundation::linear::LentNothrowCall<Body&&, core::FixedList<core::ViewMut<T, Fresh>, N>&>
         && core::FrameResult<::foundation::linear::lent_result_t<Body&&, core::FixedList<core::ViewMut<T, Fresh>, N>&>,
                              Fresh>
         && ::foundation::linear::HoldsNoLinearValue<Body> && core::StoresNoBorrowOutside<Body>
[[nodiscard]]
CRUCIBLE_INLINE ::foundation::core::scope_result_t<Fresh,
                                                   detail::listed_window_return_t<Body, T, Fresh, N, Align, Place>>
with_mut_windows(AlignedBytes<Align, Place>&& block, core::FixedList<ByteWindow, N> const& windows,
                 Body&& body) noexcept;

template <class T, class... Refused, std::size_t N, class Body, std::size_t Align, core::StoragePlace Place,
          ::foundation::brand::IsBrand Fresh = CRUCIBLE_SCOPE_BRAND>
    requires(sizeof...(Refused) == 0) && (N <= max_block_windows)
         && core::UniqueTarget<T> && lifetime::ImplicitLifetimeThroughout<T> && core::BitValid<T>
         && detail::WindowBody<Body&&, core::ViewMut<T, Fresh>, N>
         && core::FrameResult<detail::window_body_result_t<Body&&, core::ViewMut<T, Fresh>, N>, Fresh>
         && ::foundation::linear::HoldsNoLinearValue<Body> && core::StoresNoBorrowOutside<Body>
[[nodiscard]]
CRUCIBLE_INLINE ::foundation::core::scope_result_t<Fresh,
                                                   detail::fixed_window_return_t<Body, T, Fresh, N, Align, Place>>
with_mut_windows(AlignedBytes<Align, Place>&& block, core::FixedArray<ByteWindow, N> const& windows,
                 Body&& body) noexcept;

template <class T, class... Refused, std::size_t N, class Body, std::size_t Align, core::StoragePlace Place,
          ::foundation::brand::IsBrand Fresh = CRUCIBLE_SCOPE_BRAND>
    requires(sizeof...(Refused) == 0) && (N <= max_block_windows)
         && core::UniqueTarget<T> && lifetime::ImplicitLifetimeThroughout<T> && core::BitValid<T>
         && ::foundation::linear::LentNothrowCall<Body&&, core::FixedList<core::ViewMut<T, Fresh>, N>&>
         && core::FrameResult<::foundation::linear::lent_result_t<Body&&, core::FixedList<core::ViewMut<T, Fresh>, N>&>,
                              Fresh>
         && ::foundation::linear::HoldsNoLinearValue<Body> && core::StoresNoBorrowOutside<Body>
[[nodiscard]]
CRUCIBLE_INLINE ::foundation::core::scope_result_t<Fresh, detail::held_window_return_t<Body, T, Fresh, N, Align, Place>>
with_mut_windows(core::Option<AlignedBytes<Align, Place>>&& block, core::FixedList<ByteWindow, N> const& windows,
                 Body&& body) noexcept;

template <class T, class... Refused, std::size_t N, class Body, ::foundation::brand::IsBrand Outer, std::size_t Extent,
          ::foundation::brand::IsBrand Fresh = CRUCIBLE_SCOPE_BRAND>
    requires(sizeof...(Refused) == 0) && (N <= max_block_windows)
         && core::UniqueTarget<T> && lifetime::ImplicitLifetimeThroughout<T> && core::BitValid<T>
         && ::foundation::linear::LentNothrowCall<Body&&, core::FixedList<core::ViewMut<T, Fresh>, N>&>
         && core::FrameResult<::foundation::linear::lent_result_t<Body&&, core::FixedList<core::ViewMut<T, Fresh>, N>&>,
                              Fresh>
         && ::foundation::linear::HoldsNoLinearValue<Body> && core::StoresNoBorrowOutside<Body>
[[nodiscard]] CRUCIBLE_INLINE ::foundation::core::scope_result_t<Fresh, detail::lent_window_return_t<Body, T, Fresh, N>>
with_mut_windows(core::ViewMut<std::uint8_t, Outer, Extent>&& bytes, core::FixedList<ByteWindow, N> const& windows,
                 Body&& body) noexcept;

namespace core {

// The door of a tested window of a block to the raw constructors of a View
// (the doors of the owners above this header of foundation/core/Region.h).
// The invariant: each window that reaches the door passed has_rising_windows_ or
// find_window_refusal_ for T against the View of its block.  So the start of the
// lifetime of its elements needs no second check, because each of the two tests
// gives the three facts of a start:
//   - The first byte is aligned for T.
//   - The count of T is at most max_view_count(sizeof(T)), because the window
//     lies inside a View, which holds at most max_view_count(1) bytes.
//   - The first byte is not null when the window holds an element, because a
//     View holds a pointer that is not null for each count above zero.
// The View of the started elements then holds live elements only.  The lends of
// the two forms of the windows are its friends, and a home owner row of
// utils/rule-table.txt keeps this definition in this header.
class TestedWindowDoor final : ::foundation::NoObject<TestedWindowDoor> {
    template <class T, class Fresh, std::size_t BlockAlign, std::size_t N, class Body>
    friend core::Result<::foundation::core::body_value_t<::foundation::detail::listed_body_result_t<Body, T, Fresh, N>>,
                        WindowRefusal>
    foundation::detail::lend_listed_windows_(core::detail::FrameKey const& key, core::View<std::uint8_t> bytes,
                                             core::FixedList<ByteWindow, N> const& windows, Body&& body) noexcept;
    template <class T, class Fresh, std::size_t BlockAlign, std::size_t N, class Body>
    friend core::Result<
        ::foundation::core::body_value_t<::foundation::detail::window_body_result_t<Body, ViewMut<T, Fresh>, N>>,
        WindowRefusal>
    foundation::detail::lend_fixed_windows_(core::detail::FrameKey const& key, core::View<std::uint8_t> bytes,
                                            core::FixedArray<ByteWindow, N> const& windows, Body&& body) noexcept;

    // The elements of a tested window of the block from block_first, after the
    // start of their lifetime, with no check.
    template <class T>
    [[nodiscard]] CRUCIBLE_INLINE static View<T> started_run_(std::uint8_t* block_first, ByteWindow window) noexcept {
        std::size_t const count = window.length().raw() / sizeof(T);
        return View<T>{lifetime::detail::start_storage_<T>(block_first + window.start().raw(), count), count};
    }
};

// The door of the frame doors of the windows of a block to the key of the
// frame doors (the doors of the owners above foundation/core/Frame.h).  Its
// one member is private.  The invariant: a frame door of a block holds the
// block by move in its frame, and lends its windows with the scope brand of its
// call.  A KeyedBytes holds its block and its own key in place, and the gate
// of its two window doors refuses a body that reaches it, so no second frame
// of the windows of the block is open.  The two frame doors of the windows of
// an AlignedBytes, the frame door of an Option of an AlignedBytes, which holds
// the Option by move in its frame too, the frame door of a ViewMut of bytes, which
// takes the one writer of the bytes out of its caller, and the class KeyedBytes are
// its friends.  Each door passes
// the key to the lend of its windows, which builds each ViewMut.  A home owner
// row of utils/rule-table.txt keeps this definition in this header.
class AlignedBytesFrameKeyDoor final : ::foundation::NoObject<AlignedBytesFrameKeyDoor> {
    template <class T, class... Refused, std::size_t N, class Body, std::size_t Align, StoragePlace Place,
              ::foundation::brand::IsBrand Fresh>
        requires(sizeof...(Refused) == 0) && (N <= max_block_windows)
             && UniqueTarget<T> && lifetime::ImplicitLifetimeThroughout<T> && BitValid<T>
             && ::foundation::linear::LentNothrowCall<Body&&, FixedList<ViewMut<T, Fresh>, N>&>
             && FrameResult<::foundation::linear::lent_result_t<Body&&, FixedList<ViewMut<T, Fresh>, N>&>, Fresh>
             && ::foundation::linear::HoldsNoLinearValue<Body> && StoresNoBorrowOutside<Body>
    friend auto ::foundation::with_mut_windows(AlignedBytes<Align, Place>&& block,
                                               core::FixedList<ByteWindow, N> const& windows, Body&& body) noexcept
        -> ::foundation::core::scope_result_t<Fresh, detail::listed_window_return_t<Body, T, Fresh, N, Align, Place>>;
    template <class T, class... Refused, std::size_t N, class Body, std::size_t Align, StoragePlace Place,
              ::foundation::brand::IsBrand Fresh>
        requires(sizeof...(Refused) == 0) && (N <= max_block_windows)
             && UniqueTarget<T> && lifetime::ImplicitLifetimeThroughout<T> && BitValid<T>
             && ::foundation::detail::WindowBody<Body&&, ViewMut<T, Fresh>, N>
             && FrameResult<::foundation::detail::window_body_result_t<Body&&, ViewMut<T, Fresh>, N>, Fresh>
             && ::foundation::linear::HoldsNoLinearValue<Body> && StoresNoBorrowOutside<Body>
    friend auto ::foundation::with_mut_windows(AlignedBytes<Align, Place>&& block,
                                               core::FixedArray<ByteWindow, N> const& windows, Body&& body) noexcept
        -> ::foundation::core::scope_result_t<Fresh, detail::fixed_window_return_t<Body, T, Fresh, N, Align, Place>>;
    template <class T, class... Refused, std::size_t N, class Body, std::size_t Align, StoragePlace Place,
              ::foundation::brand::IsBrand Fresh>
        requires(sizeof...(Refused) == 0) && (N <= max_block_windows)
             && UniqueTarget<T> && lifetime::ImplicitLifetimeThroughout<T> && BitValid<T>
             && ::foundation::linear::LentNothrowCall<Body&&, FixedList<ViewMut<T, Fresh>, N>&>
             && FrameResult<::foundation::linear::lent_result_t<Body&&, FixedList<ViewMut<T, Fresh>, N>&>, Fresh>
             && ::foundation::linear::HoldsNoLinearValue<Body> && StoresNoBorrowOutside<Body>
    friend auto ::foundation::with_mut_windows(core::Option<AlignedBytes<Align, Place>>&& block,
                                               core::FixedList<ByteWindow, N> const& windows, Body&& body) noexcept
        -> ::foundation::core::scope_result_t<Fresh, detail::held_window_return_t<Body, T, Fresh, N, Align, Place>>;
    template <class T, class... Refused, std::size_t N, class Body, ::foundation::brand::IsBrand Outer,
              std::size_t Extent, ::foundation::brand::IsBrand Fresh>
        requires(sizeof...(Refused) == 0) && (N <= max_block_windows)
             && UniqueTarget<T> && lifetime::ImplicitLifetimeThroughout<T> && BitValid<T>
             && ::foundation::linear::LentNothrowCall<Body&&, FixedList<ViewMut<T, Fresh>, N>&>
             && FrameResult<::foundation::linear::lent_result_t<Body&&, FixedList<ViewMut<T, Fresh>, N>&>, Fresh>
             && ::foundation::linear::HoldsNoLinearValue<Body> && StoresNoBorrowOutside<Body>
    friend auto ::foundation::with_mut_windows(core::ViewMut<std::uint8_t, Outer, Extent>&& bytes,
                                               core::FixedList<ByteWindow, N> const& windows, Body&& body) noexcept
        -> ::foundation::core::scope_result_t<Fresh, detail::lent_window_return_t<Body, T, Fresh, N>>;
    template <class Brand, std::size_t Align, StoragePlace Place>
        requires IsKeyBrand<Brand> && ::foundation::detail::BlockAlignment<Align>
    friend class ::foundation::KeyedBytes;

    // The key of the frame doors, for the windows of a block in a frame.
    [[nodiscard]] CRUCIBLE_INLINE static constexpr detail::FrameKey key_() noexcept { return detail::FrameDoor::key(); }
};

}  // namespace core

namespace detail {

// The size and the alignment of the element of the windows.  The finder of a
// refusal takes them as values, so one function serves each element type.
struct WindowElement final {
    core::ByteCount size{std::size_t{1}};
    core::ByteCount alignment{std::size_t{1}};
};
template <class T>
inline constexpr WindowElement element_of_windows_{.size = core::ByteCount{sizeof(T)},
                                                   .alignment = core::ByteCount{alignof(T)}};

// The refusal of the first window that ends past the bytes, holds a part of an
// element or starts at an address with no alignment for the element, then the
// refusal of a pair that shares a byte, or no value for windows that the block
// can lend.  It stands out of line in src/foundation/AlignedBytes.cpp: only a
// refused window and a list in no rising order reach it, and in place its 150 or so
// instructions are more than the rest of a door.  Complexity: O(W) for the windows
// and O(W^2) for the pairs.
[[nodiscard]] core::Option<WindowRefusal> find_window_refusal_(core::View<std::uint8_t const> bytes,
                                                               core::View<ByteWindow const> windows,
                                                               WindowElement element) noexcept;

// True when one pass over the windows proves that the block can lend each of
// them for T.  BlockAlign is the alignment of the first byte that the type of
// the block proves.  The pass proves windows in a rising order, where each
// window starts at or after the end of the window before it:
//   - No start and no length has its top bit, so no end wraps.
//   - The ends rise, so the end of the last window bounds each window.
//   - Two windows in a rising order share no byte.
//   - The first byte of the block and each start are a multiple of the
//     alignment of T, so the first byte of each window is one too.
// A false tells nothing: the windows can stand in a different order, and
// find_window_refusal_ then gives the answer.  Complexity: O(W), one compare
// of two windows for each window.
template <class T, std::size_t BlockAlign>
[[nodiscard]] CRUCIBLE_INLINE bool has_rising_windows_(core::View<std::uint8_t const> bytes,
                                                       core::View<ByteWindow const> windows) noexcept {
    // One mask tests the top bits, the alignment and the whole elements of a
    // size that is a power of two.  For such an element that is larger than its
    // alignment, the mask also sends a start between two multiples of the size
    // to the finder, which admits it.
    constexpr bool is_masked_size = core::has_single_bit(sizeof(T));
    constexpr std::size_t top_bit = ~(~std::size_t{0} >> 1);
    constexpr std::size_t refused_bits = top_bit | ((is_masked_size ? sizeof(T) : alignof(T)) - 1);
    std::size_t joined = 0;
    if constexpr (BlockAlign < alignof(T)) {
        joined = __builtin_bit_cast(std::uintptr_t, first_of_(core::detail::BaseLayerRead{}, bytes));
    }
    std::size_t end = 0;
    for (ByteWindow const& window : windows) {
        std::size_t const start = window.start().raw();
        std::size_t const length = window.length().raw();
        if (start < end) {
            return false;
        }
        if constexpr (!is_masked_size) {
            if (length % sizeof(T) != 0) {
                return false;
            }
        }
        joined |= start | length;
        end = start + length;
    }
    if (end > bytes.size()) {
        return false;
    }
    if ((joined & refused_bits) != 0) {
        return false;
    }
    return true;
}

// The windows of the form of a list, tested, and the views lent to body (the
// windows).  The doors of a block, of a keyed block and of a ViewMut of bytes call
// it with the View of the bytes, the brand of their frame and the key of the frame
// doors, which only they hold.  Each window gives one view, so the list of the
// views has the count of the windows.  The views and the call of body stand in the
// frame of the caller, so the compiler sees the body and the windows together.
// Complexity: the test of the windows, O(W) for the views, and the cost of body.
template <class T, class Fresh, std::size_t BlockAlign, std::size_t N, class Body>
[[nodiscard]] CRUCIBLE_INLINE core::Result<core::body_value_t<listed_body_result_t<Body, T, Fresh, N>>, WindowRefusal>
lend_listed_windows_(core::detail::FrameKey const& key, core::View<std::uint8_t> bytes,
                     core::FixedList<ByteWindow, N> const& windows, Body&& body) noexcept {
    using Given = listed_body_result_t<Body, T, Fresh, N>;
    if (!has_rising_windows_<T, BlockAlign>(bytes, windows.view())) [[unlikely]] {
        for (WindowRefusal const refusal : find_window_refusal_(bytes, windows.view(), element_of_windows_<T>)) {
            return core::err(refusal);
        }
    }
    std::uint8_t* const first = first_of_(core::detail::BaseLayerRead{}, bytes);
    auto views = core::map_list_copies(windows, [&key, first] [[gnu::always_inline]] (ByteWindow window) noexcept {
        return core::ViewMut<T, Fresh>{key, core::TestedWindowDoor::started_run_<T>(first, window)};
    });
    if constexpr (std::is_void_v<Given>) {
        ::foundation::linear::call_lent(static_cast<Body&&>(body), views);
        return core::Unit{};
    } else {
        return ::foundation::linear::call_lent(static_cast<Body&&>(body), views);
    }
}

}  // namespace detail

// The frame door of some windows of a block (the windows).  The block moves
// into the frame, and the door gives it back after the Result.  body gets
// a reference to a FixedList of one ViewMut<T, Fresh> for each window, in the
// order of the windows, and the Result holds its result, or Unit for a body
// that gives void.  A ViewMut does not copy, so a body that takes the list by
// value does not fit, and the list never moves out of the frame.
// A refused window gives its WindowRefusal, and body does not run.  Each
// window starts the lifetime of its elements of T over its bytes
// (start_as_array of foundation/core/Array.h), so T is an implicit-lifetime
// type throughout.  The pack refuses each explicit argument after T, so no
// caller names the brand of the frame.  Complexity: O(W) for windows in a rising
// order, O(W^2) for each other order, with W at most max_block_windows, and the
// cost of the body.
template <class T, class... Refused, std::size_t N, class Body, std::size_t Align, core::StoragePlace Place,
          ::foundation::brand::IsBrand Fresh>
    requires(sizeof...(Refused) == 0) && (N <= max_block_windows)
         && core::UniqueTarget<T> && lifetime::ImplicitLifetimeThroughout<T> && core::BitValid<T>
         && ::foundation::linear::LentNothrowCall<Body&&, core::FixedList<core::ViewMut<T, Fresh>, N>&>
         && core::FrameResult<::foundation::linear::lent_result_t<Body&&, core::FixedList<core::ViewMut<T, Fresh>, N>&>,
                              Fresh>
         && ::foundation::linear::HoldsNoLinearValue<Body> && core::StoresNoBorrowOutside<Body>
[[nodiscard]]
CRUCIBLE_INLINE ::foundation::core::scope_result_t<Fresh,
                                                   detail::listed_window_return_t<Body, T, Fresh, N, Align, Place>>
with_mut_windows(AlignedBytes<Align, Place>&& block, core::FixedList<ByteWindow, N> const& windows,
                 Body&& body) noexcept {
    AlignedBytes<Align, Place> held{std::move(block)};
    return {detail::lend_listed_windows_<T, Fresh, Align>(core::AlignedBytesFrameKeyDoor::key_(), held.view(), windows,
                                                          static_cast<Body&&>(body)),
            std::move(held)};
}

// A body whose result holds a borrow or names the brand of the frame binds
// to this overload, so the refusal gives its reason.
template <class T, class... Refused, std::size_t N, class Body, std::size_t Align, core::StoragePlace Place,
          ::foundation::brand::IsBrand Fresh = CRUCIBLE_SCOPE_BRAND>
    requires(sizeof...(Refused) == 0) && (N <= max_block_windows) && core::UniqueTarget<T>
             && ::foundation::linear::LentNothrowCall<Body&&, core::FixedList<core::ViewMut<T, Fresh>, N>&>
             && (!core::FrameResult<
                 ::foundation::linear::lent_result_t<Body &&, core::FixedList<core::ViewMut<T, Fresh>, N>&>, Fresh>)
void with_mut_windows(AlignedBytes<Align, Place>&& block, core::FixedList<ByteWindow, N> const& windows,
                      Body&& body) = delete(CRUCIBLE_FRAME_RESULT_REFUSAL);

// More windows than the check of overlap compares bind to this overload.
template <class T, class... Refused, std::size_t N, class Body, std::size_t Align, core::StoragePlace Place>
    requires(N > max_block_windows)
void with_mut_windows(AlignedBytes<Align, Place>&& block, core::FixedList<ByteWindow, N> const& windows, Body&& body) =
    delete("with_mut_windows takes at most max_block_windows windows, because its check of overlap compares each pair");

// A named block stays with the caller while the body runs, so the body could
// open a second frame of its windows, or end its bytes.
template <class T, class... Refused, std::size_t N, class Body, std::size_t Align, core::StoragePlace Place>
void with_mut_windows(AlignedBytes<Align, Place>& block, core::FixedList<ByteWindow, N> const& windows, Body&& body) =
    delete("with_mut_windows takes the block into its frame and gives it back after the Result: pass std::move(block), "
           "and keep the block that the call returns");

// The frame door of the windows of a block in an Option, for a holder that
// can hold no block (the windows).  The Option moves into the frame.  A full
// Option lends the windows of its block, as the door of a block does, and an
// empty Option lends them as a block of no byte: each window that holds an
// element gives outside_block, and body runs when no window holds one.  The
// door gives the Option back after the Result.  Complexity: as the door of a
// block.
template <class T, class... Refused, std::size_t N, class Body, std::size_t Align, core::StoragePlace Place,
          ::foundation::brand::IsBrand Fresh>
    requires(sizeof...(Refused) == 0) && (N <= max_block_windows)
         && core::UniqueTarget<T> && lifetime::ImplicitLifetimeThroughout<T> && core::BitValid<T>
         && ::foundation::linear::LentNothrowCall<Body&&, core::FixedList<core::ViewMut<T, Fresh>, N>&>
         && core::FrameResult<::foundation::linear::lent_result_t<Body&&, core::FixedList<core::ViewMut<T, Fresh>, N>&>,
                              Fresh>
         && ::foundation::linear::HoldsNoLinearValue<Body> && core::StoresNoBorrowOutside<Body>
[[nodiscard]]
CRUCIBLE_INLINE ::foundation::core::scope_result_t<Fresh, detail::held_window_return_t<Body, T, Fresh, N, Align, Place>>
with_mut_windows(core::Option<AlignedBytes<Align, Place>>&& block, core::FixedList<ByteWindow, N> const& windows,
                 Body&& body) noexcept {
    using Block = AlignedBytes<Align, Place>;
    using Held = core::Option<Block>;
    // An empty Option gives a block of no byte, so the frame holds one name for
    // the two cases and calls body at one place.
    Block held = std::move(block).match([](Block full) noexcept { return full; },
                                        [] noexcept { return Block{detail::AlignedBytesDoor::key(), {}}; });
    return {detail::lend_listed_windows_<T, Fresh, Align>(core::AlignedBytesFrameKeyDoor::key_(), held.view(), windows,
                                                          static_cast<Body&&>(body)),
            held.size() == 0 ? Held{core::none} : Held::some(std::move(held))};
}

// The frame door of some windows of the bytes of a ViewMut (the windows).  The
// frame of a different door lends the ViewMut, and that door holds the owner.
// The ViewMut moves into this frame, so the bytes keep one writer: the body
// writes them through the ViewMuts of the windows, and the name of the caller
// has no byte after the call.  There is no owner to give back, so the door
// gives the Result alone.  The type of the ViewMut proves no alignment, so the
// test of the first byte stays.  Complexity: as the door of a block.
template <class T, class... Refused, std::size_t N, class Body, ::foundation::brand::IsBrand Outer, std::size_t Extent,
          ::foundation::brand::IsBrand Fresh>
    requires(sizeof...(Refused) == 0) && (N <= max_block_windows)
         && core::UniqueTarget<T> && lifetime::ImplicitLifetimeThroughout<T> && core::BitValid<T>
         && ::foundation::linear::LentNothrowCall<Body&&, core::FixedList<core::ViewMut<T, Fresh>, N>&>
         && core::FrameResult<::foundation::linear::lent_result_t<Body&&, core::FixedList<core::ViewMut<T, Fresh>, N>&>,
                              Fresh>
         && ::foundation::linear::HoldsNoLinearValue<Body> && core::StoresNoBorrowOutside<Body>
[[nodiscard]] CRUCIBLE_INLINE ::foundation::core::scope_result_t<Fresh, detail::lent_window_return_t<Body, T, Fresh, N>>
with_mut_windows(core::ViewMut<std::uint8_t, Outer, Extent>&& bytes, core::FixedList<ByteWindow, N> const& windows,
                 Body&& body) noexcept {
    core::View<std::uint8_t> const run = core::detail::take_run_(bytes);
    return detail::lend_listed_windows_<T, Fresh, 1>(core::AlignedBytesFrameKeyDoor::key_(), run, windows,
                                                     static_cast<Body&&>(body));
}

// The refused calls of the door of a ViewMut, each with its reason: a result that
// leaves the frame, too many windows, a named ViewMut, a body that holds a linear
// value, and an element with a bit pattern that is no value.
template <class T, class... Refused, std::size_t N, class Body, ::foundation::brand::IsBrand Outer, std::size_t Extent,
          ::foundation::brand::IsBrand Fresh = CRUCIBLE_SCOPE_BRAND>
    requires(sizeof...(Refused) == 0) && (N <= max_block_windows) && core::UniqueTarget<T>
             && ::foundation::linear::LentNothrowCall<Body&&, core::FixedList<core::ViewMut<T, Fresh>, N>&>
             && (!core::FrameResult<
                 ::foundation::linear::lent_result_t<Body &&, core::FixedList<core::ViewMut<T, Fresh>, N>&>, Fresh>)
void with_mut_windows(core::ViewMut<std::uint8_t, Outer, Extent>&& bytes, core::FixedList<ByteWindow, N> const& windows,
                      Body&& body) = delete(CRUCIBLE_FRAME_RESULT_REFUSAL);
template <class T, class... Refused, std::size_t N, class Body, ::foundation::brand::IsBrand Outer, std::size_t Extent>
    requires(N > max_block_windows)
void with_mut_windows(core::ViewMut<std::uint8_t, Outer, Extent>&& bytes, core::FixedList<ByteWindow, N> const& windows,
                      Body&& body) =
    delete("with_mut_windows takes at most max_block_windows windows, because its check of overlap compares each pair");
template <class T, class... Refused, std::size_t N, class Body, ::foundation::brand::IsBrand Outer, std::size_t Extent>
void with_mut_windows(core::ViewMut<std::uint8_t, Outer, Extent>& bytes, core::FixedList<ByteWindow, N> const& windows,
                      Body&& body) = delete("with_mut_windows takes the ViewMut into its frame, so the bytes keep one "
                                            "writer: pass std::move(bytes)");
template <class T, class... Refused, std::size_t N, class Body, ::foundation::brand::IsBrand Outer, std::size_t Extent>
    requires(!::foundation::linear::HoldsNoLinearValue<Body>)
void with_mut_windows(core::ViewMut<std::uint8_t, Outer, Extent>&& bytes, core::FixedList<ByteWindow, N> const& windows,
                      Body&& body) = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);
template <class T, class... Refused, std::size_t N, class Body, ::foundation::brand::IsBrand Outer, std::size_t Extent>
    requires lifetime::ImplicitLifetimeThroughout<T> && (!core::BitValid<T>)
              && ::foundation::linear::HoldsNoLinearValue<Body>
void with_mut_windows(core::ViewMut<std::uint8_t, Outer, Extent>&& bytes, core::FixedList<ByteWindow, N> const& windows,
                      Body&& body) =
    delete("the bytes of a window hold values that no element wrote, so its element holds a value for each bit pattern "
           "(BitValid): read a bool or an enumeration as its integer, and decode it with enum_from");

// ── The windows of a static count ──────────────────────────────────────────

namespace detail {

// The windows of a static count, tested, and the views lent to body (the doors
// below).  The test is that of the form of a list, and the compiler unrolls its loop
// of N turns.  Each ViewMut goes to body as an argument of its own, so no array of
// views lives in the frame.  The windows do not overlap, so the order of the starts of
// their lifetimes does not change a byte.  Complexity: the test of the windows, and
// the cost of body.
template <class T, class Fresh, std::size_t BlockAlign, std::size_t N, class Body>
[[nodiscard]]
CRUCIBLE_INLINE core::Result<core::body_value_t<window_body_result_t<Body, core::ViewMut<T, Fresh>, N>>, WindowRefusal>
lend_fixed_windows_(core::detail::FrameKey const& key, core::View<std::uint8_t> bytes,
                    core::FixedArray<ByteWindow, N> const& windows, Body&& body) noexcept {
    using Given = window_body_result_t<Body, core::ViewMut<T, Fresh>, N>;
    if (!has_rising_windows_<T, BlockAlign>(bytes, windows.view())) [[unlikely]] {
        for (WindowRefusal const refusal : find_window_refusal_(bytes, windows.view(), element_of_windows_<T>)) {
            return core::err(refusal);
        }
    }
    std::uint8_t* const first = first_of_(core::detail::BaseLayerRead{}, bytes);
    auto const lend_each = [&]<std::size_t... Positions> [[gnu::always_inline]] (
                               std::index_sequence<Positions...> /*positions*/) noexcept -> Given {
        return ::foundation::linear::call_lent(
            static_cast<Body&&>(body),
            core::ViewMut<T, Fresh>{
                key, core::TestedWindowDoor::started_run_<T>(first, windows.at(core::index<Positions>()))}...);
    };
    if constexpr (std::is_void_v<Given>) {
        lend_each(std::make_index_sequence<N>{});
        return core::Unit{};
    } else {
        return lend_each(std::make_index_sequence<N>{});
    }
}

}  // namespace detail

// The frame door of a static count of windows of a block (the windows).  The
// block moves into the frame, and the door gives it back after the Result.
// The count N is a template parameter, and the windows are a FixedArray of N.
// body gets N arguments, one ViewMut<T, Fresh> for each window, in the order of
// the windows, so it takes each by value or by a forwarding reference.  No array
// of views lives in the frame.  The Result holds the result of body, or Unit for a
// body that gives void.  The test and the refusals are those of the form of a
// list, in the same order: each window in order, then the pairs.  Complexity: as
// the door of a list.
template <class T, class... Refused, std::size_t N, class Body, std::size_t Align, core::StoragePlace Place,
          ::foundation::brand::IsBrand Fresh>
    requires(sizeof...(Refused) == 0) && (N <= max_block_windows)
         && core::UniqueTarget<T> && lifetime::ImplicitLifetimeThroughout<T> && core::BitValid<T>
         && detail::WindowBody<Body&&, core::ViewMut<T, Fresh>, N>
         && core::FrameResult<detail::window_body_result_t<Body&&, core::ViewMut<T, Fresh>, N>, Fresh>
         && ::foundation::linear::HoldsNoLinearValue<Body> && core::StoresNoBorrowOutside<Body>
[[nodiscard]]
CRUCIBLE_INLINE ::foundation::core::scope_result_t<Fresh,
                                                   detail::fixed_window_return_t<Body, T, Fresh, N, Align, Place>>
with_mut_windows(AlignedBytes<Align, Place>&& block, core::FixedArray<ByteWindow, N> const& windows,
                 Body&& body) noexcept {
    AlignedBytes<Align, Place> held{std::move(block)};
    return {detail::lend_fixed_windows_<T, Fresh, Align>(core::AlignedBytesFrameKeyDoor::key_(), held.view(), windows,
                                                         static_cast<Body&&>(body)),
            std::move(held)};
}

// A body whose result holds a borrow or names the brand of the frame binds
// to this overload, so the refusal gives its reason.
template <class T, class... Refused, std::size_t N, class Body, std::size_t Align, core::StoragePlace Place,
          ::foundation::brand::IsBrand Fresh = CRUCIBLE_SCOPE_BRAND>
    requires(sizeof...(Refused) == 0) && (N <= max_block_windows)
             && core::UniqueTarget<T> && detail::WindowBody<Body&&, core::ViewMut<T, Fresh>, N>
             && (!core::FrameResult<detail::window_body_result_t<Body &&, core::ViewMut<T, Fresh>, N>, Fresh>)
void with_mut_windows(AlignedBytes<Align, Place>&& block, core::FixedArray<ByteWindow, N> const& windows,
                      Body&& body) = delete(CRUCIBLE_FRAME_RESULT_REFUSAL);

// More windows than the check of overlap compares bind to this overload.
template <class T, class... Refused, std::size_t N, class Body, std::size_t Align, core::StoragePlace Place>
    requires(N > max_block_windows)
void with_mut_windows(AlignedBytes<Align, Place>&& block, core::FixedArray<ByteWindow, N> const& windows, Body&& body) =
    delete("with_mut_windows takes at most max_block_windows windows, because its check of overlap compares each pair");

// A named block stays with the caller while the body runs, so the body could
// open a second frame of its windows, or end its bytes.
template <class T, class... Refused, std::size_t N, class Body, std::size_t Align, core::StoragePlace Place>
void with_mut_windows(AlignedBytes<Align, Place>& block, core::FixedArray<ByteWindow, N> const& windows, Body&& body) =
    delete("with_mut_windows takes the block into its frame and gives it back after the Result: pass std::move(block), "
           "and keep the block that the call returns");

// A body that holds a linear value by value binds to this overload, for the
// windows of a list and of a static count, so the refusal gives its reason.
template <class T, class... Refused, class Windows, class Body, std::size_t Align, core::StoragePlace Place>
    requires(!::foundation::linear::HoldsNoLinearValue<Body>)
void with_mut_windows(AlignedBytes<Align, Place>&& block, Windows const& windows,
                      Body&& body) = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);

// An element with a bit pattern that is no value, such as a bool or a closed
// enumeration, binds to this overload, for the windows of a list and of a
// static count, so the refusal gives its reason.
template <class T, class... Refused, class Windows, class Body, std::size_t Align, core::StoragePlace Place>
    requires lifetime::ImplicitLifetimeThroughout<T> && (!core::BitValid<T>)
              && ::foundation::linear::HoldsNoLinearValue<Body>
void with_mut_windows(AlignedBytes<Align, Place>&& block, Windows const& windows, Body&& body) =
    delete("the bytes of a block hold values that no element wrote, so the element of a window holds a value for each "
           "bit pattern (BitValid): read a bool or an enumeration as its integer, and decode it with enum_from");

// ── The keyed block ────────────────────────────────────────────────────────

// A block that holds its own key and opens the frames of its windows in place:
// the holder of an AlignedBytes and of the one key of its frames (the holder
// key of foundation/core/KeyedMint.h), as a holder Keyed of
// foundation/core/Keyed.h is.  A local comes from mint_keyed(keyed_bytes_owner,
// std::move(block)), with the fresh brand of its call.  The key has the brand
// of a private member class, and no door takes a key.  Each door that takes a
// body refuses a body that reaches the block, so no code in a body opens a
// second frame of its windows.  It gives no View out of a call: with_view
// lends the View of the const bytes to a body, and a body of a frame of its
// windows writes the bytes only through the ViewMuts of the frame.  It does
// not copy or move and takes no assignment, so no move out of a second name
// ends the bytes under the ViewMuts.
template <class Brand, std::size_t Align, core::StoragePlace Place>
    requires core::IsKeyBrand<Brand> && detail::BlockAlignment<Align>
class [[nodiscard]][[= core::loan_key_mark{}]] KeyedBytes final {
    // The brand of the key of the block (the holder key).  It is private, so
    // no code outside the block names the type of the key.
    using key_brand = typename core::HolderKey<KeyedBytes>::brand;

    using run_type_ = core::View<std::uint8_t const>;

    // The block.  The one constructor takes it, because a block has no
    // default constructor.
    AlignedBytes<Align, Place> bytes_;
    // The one key of the block.  It is empty, so it takes no byte, and it
    // does not copy or move, so the block does neither.
    [[no_unique_address]] core::HolderKey<KeyedBytes> key_{};

public:
    // The block of the bytes, with the proof of the mint of the brand that
    // only the mint of foundation/core/KeyedMint.h makes.
    KeyedBytes(core::MintedBrand<Brand> /*proof*/, AlignedBytes<Align, Place>&& bytes) noexcept
        : bytes_{std::move(bytes)} {}

    // The count of bytes that the mint of the block asked for, and the
    // alignment of its first byte.
    [[nodiscard]] std::size_t size() const noexcept { return bytes_.size(); }
    [[nodiscard]] static constexpr std::size_t alignment() noexcept { return Align; }

    // The read door: body gets the View of the const bytes for the time of the
    // call, and the door gives the result of body, which holds no borrow.
    // Complexity: O(1), and the cost of body.
    template <class Body>
        requires core::KeyedViewBody<Body, std::uint8_t, key_brand, run_type_> && core::ReachesNoErasedObject<Body>
    auto with_view(Body&& body) const& noexcept {
        return ::foundation::linear::call_lent(static_cast<Body&&>(body), run_type_{bytes_.view()});
    }
    template <class Body>
        requires core::KeyedViewBody<Body, std::uint8_t, key_brand, run_type_> && (!core::ReachesNoErasedObject<Body>)
    void with_view(Body&& body) const& = delete(CRUCIBLE_ERASED_BODY_REFUSAL);
    // The twin of a body that reaches the key tests no call, as the twin of
    // call_lent does.
    template <class Body>
        requires(!core::ReachesNoLoanKey<Body, key_brand>)
    void with_view(Body&& body) const& = delete(CRUCIBLE_HOLDER_REACHING_BODY_REFUSAL);
    template <class Body>
    void with_view(Body&& body) const&& = delete("a read door of a temporary KeyedBytes lends bytes that the full "
                                                 "expression ends");

    // The frame door of some windows of the block (the windows).  It gives
    // the views as with_mut_windows of an AlignedBytes does, and its tests and
    // refusals are those of that door.  The block stays in place, and the body
    // reaches no key of the block (the gate), so no code inside the frame
    // opens a second frame of its windows.  Complexity: as with_mut_windows of
    // an AlignedBytes.
    template <class T, class... Refused, std::size_t N, class Body,
              ::foundation::brand::IsBrand Fresh = CRUCIBLE_SCOPE_BRAND>
        requires(sizeof...(Refused) == 0) && detail::KeyedWindowElement<T, N>
             && detail::KeyedListedWindowBody<Body, T, key_brand, Fresh, N> && core::ReachesNoErasedObject<Body>
    [[nodiscard]] ::foundation::core::scope_result_t<
        Fresh, core::Result<core::body_value_t<detail::listed_body_result_t<Body, T, Fresh, N>>, WindowRefusal>>
    with_mut_windows(core::FixedList<ByteWindow, N> const& windows, Body&& body) & noexcept {
        return detail::lend_listed_windows_<T, Fresh, Align>(core::AlignedBytesFrameKeyDoor::key_(), bytes_.view(),
                                                             windows, static_cast<Body&&>(body));
    }

    // The frame door of a static count of windows of the block: the door of
    // the static count of an AlignedBytes, with the block in place.
    template <class T, class... Refused, std::size_t N, class Body,
              ::foundation::brand::IsBrand Fresh = CRUCIBLE_SCOPE_BRAND>
        requires(sizeof...(Refused) == 0) && detail::KeyedWindowElement<T, N>
             && detail::KeyedFixedWindowBody<Body, T, key_brand, Fresh, N> && core::ReachesNoErasedObject<Body>
    [[nodiscard]] ::foundation::core::scope_result_t<
        Fresh, core::Result<core::body_value_t<detail::window_body_result_t<Body&&, core::ViewMut<T, Fresh>, N>>,
                            WindowRefusal>>
    with_mut_windows(core::FixedArray<ByteWindow, N> const& windows, Body&& body) & noexcept {
        return detail::lend_fixed_windows_<T, Fresh, Align>(core::AlignedBytesFrameKeyDoor::key_(), bytes_.view(),
                                                            windows, static_cast<Body&&>(body));
    }

    // A body of a frame of windows that reaches the block binds to these
    // overloads, so the refusal gives its reason.  They test no call, as the
    // twin of call_lent does.
    template <class T, class... Refused, std::size_t N, class Body,
              ::foundation::brand::IsBrand Fresh = CRUCIBLE_SCOPE_BRAND>
        requires(sizeof...(Refused) == 0) && (!core::ReachesNoLoanKey<Body, key_brand>)
    void with_mut_windows(core::FixedList<ByteWindow, N> const& windows,
                          Body&& body) & = delete(CRUCIBLE_HOLDER_REACHING_BODY_REFUSAL);
    template <class T, class... Refused, std::size_t N, class Body,
              ::foundation::brand::IsBrand Fresh = CRUCIBLE_SCOPE_BRAND>
        requires(sizeof...(Refused) == 0) && (!core::ReachesNoLoanKey<Body, key_brand>)
    void with_mut_windows(core::FixedArray<ByteWindow, N> const& windows,
                          Body&& body) & = delete(CRUCIBLE_HOLDER_REACHING_BODY_REFUSAL);

    // A body that reaches an erased object binds to these overloads.  The
    // constraint of each names the gate of its door, so it binds only to a
    // body that the other gates admit.
    template <class T, class... Refused, std::size_t N, class Body,
              ::foundation::brand::IsBrand Fresh = CRUCIBLE_SCOPE_BRAND>
        requires(sizeof...(Refused) == 0) && detail::KeyedWindowElement<T, N>
                 && detail::KeyedListedWindowBody<Body, T, key_brand, Fresh, N> && (!core::ReachesNoErasedObject<Body>)
    void with_mut_windows(core::FixedList<ByteWindow, N> const& windows,
                          Body&& body) & = delete(CRUCIBLE_ERASED_BODY_REFUSAL);
    template <class T, class... Refused, std::size_t N, class Body,
              ::foundation::brand::IsBrand Fresh = CRUCIBLE_SCOPE_BRAND>
        requires(sizeof...(Refused) == 0) && detail::KeyedWindowElement<T, N>
                 && detail::KeyedFixedWindowBody<Body, T, key_brand, Fresh, N> && (!core::ReachesNoErasedObject<Body>)
    void with_mut_windows(core::FixedArray<ByteWindow, N> const& windows,
                          Body&& body) & = delete(CRUCIBLE_ERASED_BODY_REFUSAL);

    // A body that reaches no key of the block and holds a linear value by
    // value binds to this overload, for the windows of a list and of a static
    // count, so the refusal gives its reason.
    template <class T, class... Refused, class Windows, class Body>
        requires core::ReachesNoLoanKey<Body, key_brand> && (!::foundation::linear::HoldsNoLinearValue<Body>)
    void with_mut_windows(Windows const& windows, Body&& body) & = delete(CRUCIBLE_LINEAR_BODY_REFUSAL);
};

// The maker of a keyed block of the bytes of a block, for the mint of a holder
// of its own key of foundation/core/KeyedMint.h: auto keyed =
// mint_keyed(keyed_bytes_owner, std::move(block)).  The maker takes the block
// by move: a named block would stay with the caller, and the keyed block would
// share its bytes with a second name.  Complexity: O(1), a move of two
// words.
struct KeyedBytesOwner final {
    template <core::IsKeyBrand Brand, std::size_t Align, core::StoragePlace Place>
    [[nodiscard]] KeyedBytes<Brand, Align, Place> operator()(core::MintedBrand<Brand> proof,
                                                             AlignedBytes<Align, Place>&& block) const noexcept {
        return KeyedBytes<Brand, Align, Place>{proof, std::move(block)};
    }

    template <core::IsKeyBrand Brand, std::size_t Align, core::StoragePlace Place>
    void operator()(core::MintedBrand<Brand> /*proof*/, AlignedBytes<Align, Place> const& /*block*/) const =
        delete("keyed_bytes_owner takes the block into the keyed block: pass std::move(block)");
};

inline constexpr KeyedBytesOwner keyed_bytes_owner{};

}  // namespace foundation
