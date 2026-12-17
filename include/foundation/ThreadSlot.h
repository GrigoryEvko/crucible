#pragma once

// The dense slot of a thread: one index of [0, kMaxThreadSlots) for each
// live thread of the process, and one block of memory that the thread of a
// slot owns.  A sharded structure indexes its shards by the slot, as a
// variable of each CPU of Linux is one offset into the area of each CPU.
//
//   ThreadSlot                 the slot of one thread: a strong index below
//                              kMaxThreadSlots
//   current_thread_slot()      the slot of the calling thread.  The first
//                              call of a thread claims its slot
//   current_thread_slot_key()  the slot of the calling thread and the live
//                              generation of the slot, the key of a value
//                              that outlives the thread
//   bind_thread_slot(index)    claims the slot at index for the calling
//                              thread before its first use, so the workers of
//                              a pool take slots in the order of their NUMA
//                              nodes
//   slot_generation(slot)      the generation of a slot as the table holds it
//   live_thread_slots()        the count of the slots that a thread holds
//
// Table
//   The table is process-wide (CRUCIBLE_PROCESS_WIDE), so two shared
//   libraries that hold the base see one slot for one thread.  It holds one
//   generation word for each slot (foundation/core/Generation.h), each on its
//   own cache line: an even word is a free slot, an odd word a held slot.  A
//   claim takes the lowest free slot with one compare-and-swap of its word
//   from the free generation to its live generation.  The end of the thread
//   gives the next free generation back, so a key of an ended thread never
//   matches its slot again.  A slot retires after 2^31 owners and takes no
//   thread again.
//
// Thread storage
//   One initial-exec thread_local of 8 bytes holds the address of the block
//   of the slot of the thread, or null before its claim.  So the steady path
//   of current_thread_slot() is one load relative to the thread pointer, its
//   test, and the index of the block.  The claim is a cold call.
//
// Blocks
//   Each slot owns one SlotBlock of kSlotBlockBytes in one array of the
//   process, of zero pages until a thread writes them.  The first write is
//   by the owner thread, so the pages are on the NUMA node of that thread.
//   The end of a thread leaves its block as it is: a sum of a sharded counter
//   keeps the adds of each ended thread, and the next owner of the slot adds
//   to the same cell.
//
// End of a thread
//   The claim registers one hook of the end of the thread
//   (foundation/os/ThreadExit.h).  The hook frees the slot and clears the
//   thread storage, so a later use in the same thread, such as a destructor
//   of the thread storage of C++, claims again and registers again.  The hook
//   calls no allocator, so it runs in either order with the hook of the heap
//   of the thread.  A thread that ends through a fatal end of the process
//   frees nothing.
//
// Fork
//   A child after a fork holds only the thread that called fork.  The first
//   claim of the process registers one child hook (foundation/os/Fork.h),
//   which runs on that thread: it frees each held slot but its own, and
//   bumps the generation of each, so the child keeps no slot of a thread that
//   it does not have.  No claim completes before the hook is registered, so
//   each held slot is under the hook.
//
// Cells
//   A sharded object is one cell at one offset of each block, as a variable
//   of each CPU of Linux is one offset into each area.
//
//   mint_slot_offset<T>()        takes a run of the blocks for a cell of T,
//                                the same run in each block.  Cold
//   own_slot_cell(offset)        the cell of T in the block of the calling
//                                thread, which writes it with no other writer
//   release_slot_offset(offset)  gives the run back.  Cold
//
//   A process-wide map of 2048 units of 8 bytes holds the runs that an offset
//   holds.  A mint takes the lowest free run of the size and the alignment of
//   T with one compare-and-swap of one word of the map.  So a cell is at most
//   512 bytes, the 64 units of one word, with an alignment of at most 64
//   bytes.  A full map ends the process with the reason.  The cell of a new
//   offset holds T{} in each block: T{} has a zero in each byte
//   (ValueInitIsZeroBytes of foundation/Lifetime.h), and each free run holds
//   zero bytes.  So a mint writes no block, and each page of a block keeps
//   its first touch by its owner.  The cell of a slot outlives the thread:
//   the next owner of the slot reads the value of the last owner, so a sum
//   over the slots keeps the adds of each ended thread.
//
//   An offset lives for the process by default, for an object of static
//   storage.  An object with an end gives its offset back through
//   release_slot_offset, which zeroes the cell in each block that a thread
//   ever held.  The release is correct only when no thread uses the cell any
//   more, such as after a join of each writer or after the end of the last
//   handle of the object.  The owner of the object proves it.  A release
//   store of the map orders the zero bytes before the next mint of the run.
//   An offset is pinned, so no copy of it outlives its release.
//
// A full table ends the process with the reason.  A refusal of the C library
// to register a hook ends it too, because a slot that no hook frees is lost
// for good.

#include <foundation/ByteSeal.h>
#include <foundation/Lifetime.h>
#include <foundation/Platform.h>
#include <foundation/core/Array.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Convert.h>
#include <foundation/core/Generation.h>
#include <foundation/core/Index.h>

#include <cstddef>
#include <cstdint>
#include <type_traits>

namespace foundation {

// The slots of the process.  A power of two, so an index of a block is one
// mask (the thread storage).
inline constexpr std::uint32_t kMaxThreadSlots = 1024;

// The bytes of the block of one slot.
inline constexpr std::size_t kSlotBlockBytes = std::size_t{16} * 1024;

// The generation word of a slot.
using SlotGenerationWord = std::uint32_t;

// The bytes of one unit of the map of the offsets: the smallest run.
inline constexpr std::size_t kSlotUnitBytes = 8;

// The largest cell and its largest alignment: a run stays in one word of 64
// units of the map (the cells).
inline constexpr std::size_t kMaxSlotCellBytes = 64 * kSlotUnitBytes;
inline constexpr std::size_t kMaxSlotCellAlign = 64;

// The words of the map of the offsets.
inline constexpr std::uint32_t kSlotOffsetWords = kSlotBlockBytes / kMaxSlotCellBytes;

namespace detail {
class ThreadSlotDoor;
}  // namespace detail

// A type of a cell of the blocks: its lifetime starts over the zero bytes of a
// free run with the value T{} (the cells), and it fits one word of the map.
template <class T>
concept SlotCell = ::foundation::lifetime::ValueInitIsZeroBytes<T> && !std::is_const_v<T> && !std::is_volatile_v<T>
                && sizeof(T) <= kMaxSlotCellBytes && alignof(T) <= kMaxSlotCellAlign;

// The offset of one cell of T in each block.  Only mint_slot_offset makes
// one.  It is pinned: no copy of it outlives release_slot_offset.
template <SlotCell T>
class SlotOffset {
public:
    SlotOffset(SlotOffset const&) = delete(
        "a slot offset has one owner, which gives it back through release_slot_offset; a copy would outlive "
        "that release and name the cell of a later owner of the run");
    SlotOffset& operator=(SlotOffset const&) =
        delete("a slot offset has one owner, which gives it back through release_slot_offset");
    ~SlotOffset() = default;

    // The byte of the block where the cell starts.
    [[nodiscard]] constexpr std::uint32_t byte_offset() const noexcept { return byte_offset_; }

private:
    friend class detail::ThreadSlotDoor;
    constexpr explicit SlotOffset(std::uint32_t byte_offset) noexcept : byte_offset_{byte_offset} {}
    std::uint32_t byte_offset_ = 0;
    // A copy of bytes builds no offset (foundation/ByteSeal.h).
    [[no_unique_address]] ::foundation::lifetime::byte_seal seal_{};
};

// The slot of one thread.  Only the doors of this header make one, so a slot
// is always the slot of a thread at the time of its door.
class ThreadSlot {
public:
    [[nodiscard]] constexpr core::Index<kMaxThreadSlots> index() const noexcept { return index_; }
    [[nodiscard]] constexpr std::uint32_t raw() const noexcept {
        return core::wrapping_narrow<std::uint32_t>(index_.raw());
    }
    [[nodiscard]] constexpr bool operator==(ThreadSlot const& other) const noexcept = default;

private:
    friend class detail::ThreadSlotDoor;
    constexpr explicit ThreadSlot(core::Index<kMaxThreadSlots> index) noexcept : index_{index} {}
    core::Index<kMaxThreadSlots> index_;
};

// The slot of the calling thread with the live generation of the slot: the
// key of a value that outlives the thread, which a later owner of the slot
// does not match.  Only current_thread_slot_key makes one.
class ThreadSlotKey {
public:
    [[nodiscard]] constexpr ThreadSlot slot() const noexcept { return slot_; }
    [[nodiscard]] constexpr core::LiveGeneration<SlotGenerationWord> generation() const noexcept { return generation_; }

private:
    friend class detail::ThreadSlotDoor;
    constexpr ThreadSlotKey(ThreadSlot slot, core::LiveGeneration<SlotGenerationWord> generation) noexcept
        : slot_{slot}, generation_{generation} {}
    ThreadSlot slot_;
    core::LiveGeneration<SlotGenerationWord> generation_;
};

// The doors that read the thread storage.  The door class names them as its
// friends, so only they reach the block of the calling thread.
[[nodiscard, gnu::always_inline]] inline ThreadSlot current_thread_slot() noexcept;
template <SlotCell T>
[[nodiscard, gnu::always_inline]] inline T& own_slot_cell(SlotOffset<T> const& offset) noexcept;

// The refusal of bind_thread_slot.
enum class SlotBindRefusal : std::uint8_t {
    // The calling thread already holds a slot.
    already_bound,
    // Another thread holds the slot, or the slot retired.
    taken,
};

namespace detail {

// The block of one slot.  The alignment of a page keeps each block on pages
// of its own.
struct alignas(4096) SlotBlock {
    unsigned char bytes[kSlotBlockBytes]{};
};

// The generation word of one slot, on its own cache line.  The rest of the
// line is a member, so the cell has no padding byte.
struct alignas(64) ThreadSlotCell {
    core::Atomic<SlotGenerationWord> generation{SlotGenerationWord{0}};
    unsigned char rest_of_line[64 - sizeof(core::Atomic<SlotGenerationWord>)]{};
};

// The phases of the registration of the child hook of a fork, in the low two
// bits of its word.  The bits above hold the fork epoch of the claim that
// began the phase (foundation/os/Fork.h).
inline constexpr std::uint64_t kForkSweepUnarmed = 0;
inline constexpr std::uint64_t kForkSweepArming = 1;
inline constexpr std::uint64_t kForkSweepArmed = 2;
inline constexpr std::uint64_t kForkSweepPhaseBits = 3;

// The table of the process (the table).
struct ThreadSlotTable {
    ThreadSlotCell cells[kMaxThreadSlots]{};
    // The count of the held slots, for a reader of the table.
    alignas(64) core::Atomic<std::uint32_t> live_slots{std::uint32_t{0}};
    // One past the highest slot that a thread ever held.  A block at or past
    // it holds zero bytes, so a walk of the blocks stops there.
    alignas(64) core::Atomic<std::uint32_t> high_water{std::uint32_t{0}};
    // The registration of the child hook of a fork: the first claim arms it,
    // and each other claim waits until it is armed.  A claim in the child of
    // a fork that cut a registration makes the registration again.
    alignas(64) core::Atomic<std::uint64_t> fork_sweep{kForkSweepUnarmed};
    // The map of the offsets: bit k of word w is the unit 64 * w + k, set
    // while an offset holds it (the cells).
    alignas(64) core::Atomic<std::uint64_t> taken_units[kSlotOffsetWords]{};
};

CRUCIBLE_PROCESS_WIDE inline constinit ThreadSlotTable thread_slot_table{};
CRUCIBLE_PROCESS_WIDE inline constinit SlotBlock thread_slot_blocks[kMaxThreadSlots]{};
// The block of the slot of the calling thread, or null before its claim (the
// thread storage).
CRUCIBLE_PROCESS_WIDE
[[gnu::tls_model("initial-exec")]] inline constinit thread_local SlotBlock* thread_slot_block = nullptr;

// The doors of the table.  The bodies are in src/foundation/ThreadSlot.cpp.
class ThreadSlotDoor {
public:
    // The slot of a block of the array.  The blocks are one array of blocks
    // of a power of two bytes, so the index is a subtraction and a shift.
    [[nodiscard]] static ThreadSlot slot_of(SlotBlock const* block) noexcept {
        std::uintptr_t const first = __builtin_bit_cast(std::uintptr_t, &thread_slot_blocks[0]);
        std::uintptr_t const at = __builtin_bit_cast(std::uintptr_t, block);
        return ThreadSlot{core::Index<kMaxThreadSlots>::mask((at - first) / sizeof(SlotBlock))};
    }
    // The key of the slot of the calling thread with its live generation.
    [[nodiscard]] static ThreadSlotKey key_of(ThreadSlot slot,
                                              core::LiveGeneration<SlotGenerationWord> generation) noexcept {
        return ThreadSlotKey{slot, generation};
    }
    // Claims the slot at index for the calling thread.
    [[nodiscard]] static core::Result<ThreadSlot, SlotBindRefusal> bind(core::Index<kMaxThreadSlots> index) noexcept;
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

    template <SlotCell T>
    [[nodiscard]] static SlotOffset<T> mint() noexcept {
        return SlotOffset<T>{take_run(units_of<T>, align_units_of<T>)};
    }

private:
    friend auto ::foundation::current_thread_slot() noexcept -> ThreadSlot;
    template <SlotCell T>
    friend auto ::foundation::own_slot_cell(SlotOffset<T> const& offset) noexcept -> T&;

    // Claims the lowest free slot for the calling thread, and gives its
    // block.  Cold.
    [[nodiscard, gnu::cold, gnu::noinline, gnu::returns_nonnull]] static SlotBlock* claim() noexcept;

    // The block of the calling thread.  The first call of a thread claims
    // its slot.
    [[nodiscard, gnu::always_inline]] static SlotBlock* own_block() noexcept {
        SlotBlock* block = thread_slot_block;
        if (block == nullptr) [[unlikely]]
            block = claim();
        return block;
    }
};

}  // namespace detail

// The slot of the calling thread (the thread storage).  The first call of a
// thread claims the lowest free slot.  Complexity: one load after the claim,
// and linear in the slots at the claim.
[[nodiscard, gnu::always_inline]] inline ThreadSlot current_thread_slot() noexcept {
    return detail::ThreadSlotDoor::slot_of(detail::ThreadSlotDoor::own_block());
}

// The generation of a slot as the table holds it: live while a thread holds
// the slot, free or retired after its end.  One acquire load.
[[nodiscard]] inline core::SlotGeneration<SlotGenerationWord> slot_generation(ThreadSlot slot) noexcept {
    return core::SlotGeneration<SlotGenerationWord>::of_own_word(
        detail::thread_slot_table.cells[slot.raw()].generation.load_acquire());
}

// The slot of the calling thread and its live generation.  The calling
// thread holds its slot, so the generation of the slot is live.
[[nodiscard]] inline ThreadSlotKey current_thread_slot_key() noexcept {
    ThreadSlot const slot = current_thread_slot();
    return detail::ThreadSlotDoor::key_of(slot, slot_generation(slot).live_of_own_slot());
}

// Claims the slot at index for the calling thread, before its first use of
// current_thread_slot().  A pool names the slots of its workers so, in the
// order of their NUMA nodes.  The slot ends with the thread, as a claimed
// slot does.
[[nodiscard]] inline core::Result<ThreadSlot, SlotBindRefusal>
bind_thread_slot(core::Index<kMaxThreadSlots> index) noexcept {
    return detail::ThreadSlotDoor::bind(index);
}

// The count of the slots that a thread holds.  One acquire load.
[[nodiscard]] inline std::uint32_t live_thread_slots() noexcept {
    return detail::thread_slot_table.live_slots.load_acquire();
}

// One past the highest slot that a thread ever held, the bound of a walk of
// the slots.  It only grows.  One acquire load.
[[nodiscard]] inline std::uint32_t thread_slot_high_water() noexcept {
    return detail::thread_slot_table.high_water.load_acquire();
}

// A new offset of a cell of T in each block, where each block holds T{} (the
// cells).  Ends the process when the map has no free run for T.  Cold.
// Complexity: linear in the units of the map.
template <SlotCell T>
[[nodiscard]] SlotOffset<T> mint_slot_offset() noexcept {
    return detail::ThreadSlotDoor::mint<T>();
}

// The cell of T at the offset in the block of the calling thread.  The
// calling thread is the one writer of its cell.  The first call of a thread
// claims its slot.  The lifetime of the cell starts over its bytes at each
// call (start_as_array of foundation/core/Array.h), so the cell holds the
// value that the bytes hold, and the call emits no instruction for it.
// Complexity: one load of the thread storage and one add after the claim.
template <SlotCell T>
[[nodiscard, gnu::always_inline]] inline T& own_slot_cell(SlotOffset<T> const& offset) noexcept {
    detail::SlotBlock* const block = detail::ThreadSlotDoor::own_block();
    // The mint gives a run at the alignment of T in a block that holds the
    // run, so the checks of the start fold.
    void* const cell = __builtin_assume_aligned(&block->bytes[offset.byte_offset()], alignof(T));
    [[assume(cell != nullptr)]];
    return *::foundation::lifetime::start_as_array<T>(static_cast<unsigned char*>(cell), 1);
}

// Gives the run of the offset back: the cell holds T{} again in each block,
// and a later mint can take the run.  Correct only after the owner of the
// offset proves that no thread uses the cell any more (the cells).  Cold.
// Complexity: linear in the slots that a thread ever held and in the bytes
// of the cell.
template <SlotCell T>
void release_slot_offset(SlotOffset<T>&& offset) noexcept {
    detail::ThreadSlotDoor::give_run(offset.byte_offset(), detail::ThreadSlotDoor::units_of<T>);
}

}  // namespace foundation
