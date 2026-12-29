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
//   slot_generation_at(index)  the same, for the index of a slot that a
//                              reader keeps, such as a slot of another thread
//   live_thread_slots()        the count of the slots that a thread holds
//   refused_slot_ends()        the count of the claims whose hook of the end of
//                              the thread the C library refused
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
//   calls no allocator.  It runs after the hook of the session watch and before
//   the one of the heap (the places of foundation/os/ThreadExit.h).  A thread
//   that ends through a fatal end of the process frees nothing.
//
//   The C library can refuse the hook when it has no memory and the process made
//   32 thread keys before the base (the key of foundation/os/ThreadExit.h).  The
//   thread then keeps its slot and goes on, and refused_slot_ends() counts the
//   claim.  A later registration of the thread that succeeds covers the slot
//   too, and so does the return of the body of a thread of the thread door.  When
//   neither comes, the slot stays held after the thread ended: one of
//   kMaxThreadSlots for each such thread, until a fork, whose child frees it.  A
//   process that lost each slot so meets the full table at its next claim.
//
// Fork
//   A child after a fork holds only the thread that called fork.  The first
//   claim of the process registers one child hook (foundation/os/Fork.h),
//   which runs on that thread: it frees each held slot but its own, and
//   bumps the generation of each, so the child keeps no slot of a thread that
//   it does not have.  No claim completes before the hook is registered, so
//   each held slot is under the hook.  The hook leaves each block as it is,
//   so the cells of a freed slot keep their values (the fork of
//   foundation/SlotCell.h).
//
// Cells
//   A sharded object is one cell at one offset of each block.
//   foundation/SlotCell.h holds the cells: the offsets, their mint and their
//   release, and the cell of the calling thread.
//
// A full table ends the process with the reason, and so does a refusal of the C
// library to register the hooks of a fork.

#include <foundation/Platform.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Convert.h>
#include <foundation/core/Generation.h>
#include <foundation/core/Index.h>

#include <cstddef>
#include <cstdint>

namespace foundation {

// The slots of the process.  A power of two, so an index of a block is one
// mask (the thread storage).
inline constexpr std::uint32_t kMaxThreadSlots = 1024;

// The bytes of the block of one slot.
inline constexpr std::size_t kSlotBlockBytes = std::size_t{16} * 1024;

// The generation word of a slot.
using SlotGenerationWord = std::uint32_t;

namespace detail {
class ThreadSlotDoor;
}  // namespace detail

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
    // The claims whose hook of the end of the thread the C library refused (the
    // end of a thread).
    core::Atomic<std::uint32_t> refused_ends{std::uint32_t{0}};
};

CRUCIBLE_PROCESS_WIDE inline constinit ThreadSlotTable thread_slot_table{};
CRUCIBLE_PROCESS_WIDE inline constinit SlotBlock thread_slot_blocks[kMaxThreadSlots]{};
// The block of the slot of the calling thread, or null before its claim (the
// thread storage).
CRUCIBLE_PROCESS_WIDE CRUCIBLE_THREAD_CELL inline constinit thread_local SlotBlock* thread_slot_block = nullptr;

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

    // The block of the calling thread, for current_thread_slot and for the
    // cell door of foundation/SlotCell.h.  The first call of a thread claims
    // its slot.  The calling thread owns the block until its end.
    [[nodiscard, gnu::always_inline, gnu::returns_nonnull]] static SlotBlock* own_block() noexcept {
        SlotBlock* block = thread_slot_block;
        if (block == nullptr) [[unlikely]]
            block = claim();
        return block;
    }

private:
    // Claims the lowest free slot for the calling thread, and gives its
    // block.  Cold.
    [[nodiscard, gnu::cold, gnu::noinline, gnu::returns_nonnull]] static SlotBlock* claim() noexcept;
};

}  // namespace detail

// The slot of the calling thread (the thread storage).  The first call of a
// thread claims the lowest free slot.  Complexity: one load after the claim,
// and linear in the slots at the claim.
[[nodiscard, gnu::always_inline]] inline ThreadSlot current_thread_slot() noexcept {
    return detail::ThreadSlotDoor::slot_of(detail::ThreadSlotDoor::own_block());
}

// The generation of the slot at index as the table holds it: live while a
// thread holds the slot, free or retired after its end.  A reader that keeps
// the index and the generation of a slot of another thread, such as an owner
// token, tells with it whether that thread still holds the slot.  One
// acquire load.
[[nodiscard]] inline core::SlotGeneration<SlotGenerationWord>
slot_generation_at(core::Index<kMaxThreadSlots> index) noexcept {
    return core::SlotGeneration<SlotGenerationWord>::of_own_word(
        detail::thread_slot_table.cells[index.raw()].generation.load_acquire());
}

// The generation of a slot as the table holds it (slot_generation_at).  One
// acquire load.
[[nodiscard]] inline core::SlotGeneration<SlotGenerationWord> slot_generation(ThreadSlot slot) noexcept {
    return slot_generation_at(slot.index());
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

// The count of the claims in this process whose hook of the end of the thread
// the C library refused (the end of a thread).  At most as many slots stay held
// for that cause.  The count does not hold a slot that a thread claimed after its
// last hook (the uses after the hooks of foundation/os/ThreadExit.h), and a child of
// a fork starts with zero, also when its one thread has no hook.  One acquire
// load.
[[nodiscard]] inline std::uint32_t refused_slot_ends() noexcept {
    return detail::thread_slot_table.refused_ends.load_acquire();
}

// One past the highest slot that a thread ever held, the bound of a walk of
// the slots.  It only grows.  One acquire load.
[[nodiscard]] inline std::uint32_t thread_slot_high_water() noexcept {
    return detail::thread_slot_table.high_water.load_acquire();
}

}  // namespace foundation
