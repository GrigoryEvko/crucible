#pragma once

// The cells of the slot blocks: a sharded object is one cell at one offset of
// each block of foundation/ThreadSlot.h, as a variable of each CPU of Linux is
// one offset into the area of each CPU.
//
//   SlotCell<T>                  a type of a cell: T{} is zero bytes, and T
//                                fits one word of the map of the offsets
//   SlotOffset<T>                the offset of one cell of T in each block
//   mint_slot_offset<T>()        takes a run of the blocks for a cell of T,
//                                the same run in each block.  The end of the
//                                offset gives the run back.  Both are cold
//   own_slot_cell(offset)        the cell of T in the block of the calling
//                                thread, which writes it with no other writer
//   for_each_slot_word(offset, body)
//                                gives body the value of the word of each
//                                slot that a thread ever held, for a read of
//                                a sharded object (foundation/Sharded.h)
//   StaticSlotCell<T>            a cell of each block for an object of static
//                                storage, which takes its run at its first
//                                use and keeps it for the process
//
// Map of the offsets
//   A process-wide map of 2048 units of 8 bytes holds the runs that an offset
//   holds.  A mint takes the lowest free run of the size and the alignment of
//   T with one compare-and-swap of one word of the map.  So a cell is at most
//   512 bytes, the 64 units of one word, with an alignment of at most 64
//   bytes.  A full map ends the process with the reason.
//
// Zero bytes
//   The cell of a new offset holds T{} in each block: T{} has a zero in each
//   byte (ValueInitIsZeroBytes of foundation/Lifetime.h), and each free run
//   holds zero bytes.  So a mint writes no block, and each page of a block
//   keeps its first touch by its owner.  The cell of a slot outlives the
//   thread: the next owner of the slot reads the value of the last owner, so
//   a sum over the slots keeps the adds of each ended thread.
//
// Release
//   An offset owns its run.  The end of the offset gives the run back, and
//   zeroes the cell in each block that a thread ever held.  So a run goes back
//   one time, at the end of the object that holds the offset, and a use of the
//   cell after that is a use of an ended object.  No thread uses the cell at
//   the end, such as after a join of each writer or after the end of the last
//   handle of the object: the owner of the object proves it.  A release store
//   of the map orders the zero bytes before the next mint of the run.  An
//   offset is pinned, so no copy of it outlives its run.  An object of static
//   storage takes a StaticSlotCell, which keeps its run for the process.
//
// Fork
//   A child of a fork keeps only the slot of the thread that called fork:
//   the child hook of foundation/ThreadSlot.h frees each other held slot.
//   The hook leaves each block as it is, as the end of a thread does.  So in
//   the child the calling thread keeps each of its cells, and the cell of a
//   freed slot holds the value that its last owner in the parent wrote before
//   the fork.  A sum over the slots in the child thus holds the adds of the
//   parent up to the fork, and the next owner of such a slot in the child
//   reads that value, as the next owner of the slot of an ended thread does.
//   A write that a thread of the parent left half done at the fork stays half
//   done in its cell, as a read in the parent can see it at that instant.
//   No offset changes at a fork.  A thread of the parent that took a run for
//   the first use of a StaticSlotCell and did not store it before the fork
//   leaves that run taken in the child: one run of the map leaks for each
//   such thread, and the first use in the child takes a run of its own.
//
// This header stands apart from foundation/ThreadSlot.h, so a reader of the
// slot of a thread includes no lifetime start and no array of the base.  The
// cold bodies are in src/foundation/SlotCell.cpp.

#include <foundation/ByteSeal.h>
#include <foundation/Lifetime.h>
#include <foundation/Linear.h>
#include <foundation/Platform.h>
#include <foundation/ThreadSlot.h>
#include <foundation/Transfer.h>
#include <foundation/core/Array.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Scalar.h>

#include <cstddef>
#include <cstdint>
#include <meta>
#include <type_traits>

namespace foundation {

// The bytes of one unit of the map of the offsets: the smallest run.
inline constexpr std::size_t kSlotUnitBytes = 8;

// The largest cell and its largest alignment: a run stays in one word of 64
// units of the map (the map of the offsets).
inline constexpr std::size_t kMaxSlotCellBytes = 64 * kSlotUnitBytes;
inline constexpr std::size_t kMaxSlotCellAlign = 64;

// The words of the map of the offsets.
inline constexpr std::uint32_t kSlotOffsetWords = kSlotBlockBytes / kMaxSlotCellBytes;

// A type of a cell of the blocks: its lifetime starts over the zero bytes of a
// free run with the value T{} (the zero bytes), and it fits one word of the
// map.  Each closed enumeration in it names zero, so the zero bytes are a value.
template <class T>
concept SlotCell = ::foundation::lifetime::ValueInitIsZeroBytes<T> && core::detail::names_zero_throughout_at(^^T)
                && !std::is_const_v<T> && !std::is_volatile_v<T> && sizeof(T) <= kMaxSlotCellBytes
                && alignof(T) <= kMaxSlotCellAlign;

namespace detail {

// The map of the offsets: bit k of word w is the unit 64 * w + k, set while
// an offset holds it.
struct SlotCellMap {
    alignas(64) core::Atomic<std::uint64_t> taken_units[kSlotOffsetWords]{};
};

CRUCIBLE_PROCESS_WIDE inline constinit SlotCellMap slot_cell_map{};

// The doors of the map.  The bodies are in src/foundation/SlotCell.cpp.
class SlotCellDoor {
public:
    // Takes the lowest free run of units at a multiple of align_units, and
    // gives its first byte.  Ends the process when the map has no such run.
    // Cold.  Linear in the units of the map.
    [[nodiscard, gnu::cold]] static std::uint32_t take_run(std::uint32_t units, std::uint32_t align_units) noexcept;
    // Zeroes the run in each block that a thread ever held, and frees its
    // units.  Cold.  Linear in the slots and the bytes of the run.
    [[gnu::cold]] static void give_run(std::uint32_t byte_offset, std::uint32_t units) noexcept;

    // The units and the alignment in units of a cell of T.
    template <SlotCell T>
    static constexpr std::uint32_t units_of =
        static_cast<std::uint32_t>((sizeof(T) + kSlotUnitBytes - 1) / kSlotUnitBytes);
    template <SlotCell T>
    static constexpr std::uint32_t align_units_of =
        static_cast<std::uint32_t>(alignof(T) < kSlotUnitBytes ? 1 : alignof(T) / kSlotUnitBytes);
};

}  // namespace detail

// The offset of one cell of T in each block (mint_slot_offset).  It owns the run of the
// cell, and its end gives the run back (the release).  It is pinned: no copy of it
// outlives its run.  Each thread that reads the offset writes the cell
// of its own block (own_slot_cell), so the class states synchronized{}.  It shows only a
// number, so const protects no cell that it names (first_writable_cell of
// foundation/Transfer.h).
template <SlotCell T>
class [[nodiscard]][[= ::foundation::transfer::synchronized{}]] SlotOffset {
public:
    SlotOffset(SlotOffset const&) = delete(
        "a slot offset has one owner, whose end gives the run back; a copy would outlive that end and name the cell "
        "of a later owner of the run");
    SlotOffset& operator=(SlotOffset const&) = delete("a slot offset has one owner, whose end gives the run back");

    // Gives the run back: the cell holds T{} again in each block, and a later
    // mint can take the run.  The owner of the offset proves that no thread uses
    // the cell any more (the release).  Cold.  Complexity: linear in the slots
    // that a thread ever held and in the bytes of the cell.
    ~SlotOffset() { detail::SlotCellDoor::give_run(byte_offset_, detail::SlotCellDoor::units_of<T>); }

    // An offset of a free run that this call takes from the map.  Ends the process when the
    // map has no free run for T.  Cold.  Complexity: linear in the units of the map.
    [[nodiscard]] static SlotOffset take_free_run() noexcept {
        using Door = detail::SlotCellDoor;
        return SlotOffset{Door::take_run(Door::units_of<T>, Door::align_units_of<T>)};
    }

    // The byte of the block where the cell starts.
    [[nodiscard]] constexpr std::uint32_t byte_offset() const noexcept { return byte_offset_; }

private:
    constexpr explicit SlotOffset(std::uint32_t byte_offset) noexcept : byte_offset_{byte_offset} {}
    std::uint32_t byte_offset_ = 0;
    // A copy of bytes builds no offset (foundation/ByteSeal.h).
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
};

// A new offset of a cell of T in each block, where each block holds T{} (the
// zero bytes).  Ends the process when the map has no free run for T.  Cold.
// Complexity: linear in the units of the map.
template <SlotCell T>
[[nodiscard]] SlotOffset<T> mint_slot_offset() noexcept {
    return SlotOffset<T>::take_free_run();
}

// The cell of T at the offset in the block of the calling thread.  The
// calling thread is the one writer of its cell.  The first call of a thread
// claims its slot.  The lifetime of the cell starts over its bytes at each
// call (start_over_own_bytes_ of foundation/core/Array.h), so the cell holds the
// value that the bytes hold, and the call emits no instruction for it.  The
// bytes hold a T: a block starts as zero bytes, and T{} is zero bytes.
// Complexity: one load of the thread storage and one add after the claim.
template <SlotCell T>
[[nodiscard, gnu::always_inline]] inline T& own_slot_cell(SlotOffset<T> const& offset) noexcept {
    detail::SlotBlock* const block = detail::ThreadSlotDoor::own_block();
    // The mint gives a run at the alignment of T in a block that holds the
    // run, so the checks of the start fold.
    void* const cell = __builtin_assume_aligned(&block->bytes[offset.byte_offset()], alignof(T));
    [[assume(cell != nullptr)]];
    return *::foundation::lifetime::detail::start_over_own_bytes_<T>(static_cast<unsigned char*>(cell), 1);
}

// Calls body with the value of the word at the offset in the block of each
// slot that a thread ever held, in the order of the slots.  Another thread can
// write its word at the same time, so the door loads each word with acquire
// order, and body gets no reference to a cell.  A cell of more than one word
// has no walk, because no one load reads it.
// Complexity: linear in the slots that a thread ever held.
template <SlotCell T, class Body>
    requires core::detail::RawAtomicWord<T>
void for_each_slot_word(SlotOffset<T> const& offset, Body&& body) noexcept {
    std::uint32_t const high_water = thread_slot_high_water();
    for (std::uint32_t slot = 0; slot < high_water; ++slot) {
        void const* const cell =
            __builtin_assume_aligned(&detail::thread_slot_blocks[slot].bytes[offset.byte_offset()], alignof(T));
        [[assume(cell != nullptr)]];
        T const& word =
            *::foundation::lifetime::detail::start_over_own_bytes_<T>(static_cast<unsigned char const*>(cell), 1);
        ::foundation::linear::call_lent(body, core::detail::load_word<core::detail::WordOrder::acquire>(word));
    }
}

// A cell of T in each block for an object of static storage, such as the ids
// of a domain of the process (foundation/IdBatch.h).  The object is constinit
// and holds no run until its first use: the first call of own() in the
// process takes a run of the map (cold), and the object keeps the run for the
// process.  Two threads that race the first use each take a run.  One of them
// wins the compare-and-swap of the offset, and the other gives its run back.
// Each later use is one load of the offset.  The object holds the offset as a
// word and not as a SlotOffset, because a SlotOffset comes only from a mint
// at run time.  Many threads use one object (synchronized): each one writes
// only its own cell, and the one part of the object is the atomic offset.
template <SlotCell T>
class[[= ::foundation::transfer::synchronized{}]] StaticSlotCell {
public:
    constexpr StaticSlotCell() noexcept = default;
    StaticSlotCell(StaticSlotCell const&) = delete("a static cell names one run for the process, and a copy a second");
    StaticSlotCell& operator=(StaticSlotCell const&) = delete("a static cell keeps its one run for the process");
    ~StaticSlotCell() = default;

    // The cell of T in the block of the calling thread, which writes it with
    // no other writer.  The first use of a thread claims its slot.  The
    // lifetime of the cell starts over its bytes at each call, as in
    // own_slot_cell.  Complexity: one load of the offset, one load of the
    // thread storage and one add, after the first use.
    [[nodiscard, gnu::always_inline]] inline T& own() const noexcept {
        std::uint32_t taken = offset_plus_one_.load_acquire();
        if (taken == 0) [[unlikely]] {
            taken = take_run_();
        }
        detail::SlotBlock* const block = detail::ThreadSlotDoor::own_block();
        void* const cell = __builtin_assume_aligned(&block->bytes[taken - 1], alignof(T));
        [[assume(cell != nullptr)]];
        return *::foundation::lifetime::detail::start_over_own_bytes_<T>(static_cast<unsigned char*>(cell), 1);
    }

private:
    // Takes a run for the object, or reads the run of the thread that won the
    // race of the first use (the cold path).
    [[gnu::cold, gnu::noinline]] std::uint32_t take_run_() const noexcept {
        std::uint32_t const offset =
            detail::SlotCellDoor::take_run(detail::SlotCellDoor::units_of<T>, detail::SlotCellDoor::align_units_of<T>);
        if (offset_plus_one_.cas_acq_rel(0, offset + 1).is_ok()) return offset + 1;
        detail::SlotCellDoor::give_run(offset, detail::SlotCellDoor::units_of<T>);
        return offset_plus_one_.load_acquire();
    }

    // The byte offset of the run plus one, or zero before the first use.
    mutable core::Atomic<std::uint32_t> offset_plus_one_{0};
};

}  // namespace foundation
