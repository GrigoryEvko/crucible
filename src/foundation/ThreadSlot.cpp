// The cold doors of the dense slot of a thread (foundation/ThreadSlot.h): the
// claim of a slot, the end of a slot at the end of its thread, the sweep of
// the slots in the child of a fork, and the mint and the release of the runs
// of the cells.

#include <foundation/ThreadSlot.h>

#include <foundation/Platform.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Generation.h>
#include <foundation/core/Report.h>
#include <foundation/os/Fork.h>
#include <foundation/os/ThreadExit.h>

#include <cstdint>

namespace foundation::detail {

namespace {

using Generation = core::SlotGeneration<SlotGenerationWord>;

// Takes the slot at index for the calling thread when the slot is free: one
// compare-and-swap of its word from the free generation to its live
// generation.  False when another thread holds the slot, when it retired, or
// when another claim won the slot.
[[nodiscard]] bool try_take(std::uint32_t index) noexcept {
    core::Atomic<SlotGenerationWord>& word = thread_slot_table.cells[index].generation;
    Generation const seen = Generation::of_own_word(word.load_acquire());
    return seen.try_free().match(
        [&word](core::FreeGeneration<SlotGenerationWord> free) noexcept {
            return word.cas_acq_rel(free.raw(), free.started().raw()).is_ok();
        },
        [] noexcept { return false; });
}

// Ends the slot at index: the next generation of the slot, free or retired.
// The calling thread holds the slot, so its word is live.
void end_slot(std::uint32_t index) noexcept {
    core::Atomic<SlotGenerationWord>& word = thread_slot_table.cells[index].generation;
    core::LiveGeneration<SlotGenerationWord> const live =
        Generation::of_own_word(word.load_acquire()).live_of_own_slot();
    word.store_release(live.ended().raw());
    static_cast<void>(thread_slot_table.live_slots.fetch_sub_acq_rel(std::uint32_t{1}));
}

// The hook of the end of a thread that holds a slot (the end of a thread).
void release_thread_slot() noexcept {
    SlotBlock const* const block = thread_slot_block;
    if (block == nullptr) return;
    thread_slot_block = nullptr;
    end_slot(ThreadSlotDoor::slot_of(block).raw());
}

// The word of the registration of the fork hook in a phase, at the epoch of
// the calling process.
[[nodiscard]] std::uint64_t fork_sweep_word(std::uint64_t phase) noexcept {
    return (os::current_fork_epoch().raw() << 2) | phase;
}

// The child hook of a fork (the fork).  It runs on the one thread of the
// child, so no claim races with it.  The hook runs, so its registration is
// complete in the child, although the fork can come before the parent marks
// it armed.  Linear in the slots that a thread ever held.
void sweep_slots_in_child() noexcept {
    thread_slot_table.fork_sweep.store_release(fork_sweep_word(kForkSweepArmed));
    SlotBlock const* const own = thread_slot_block;
    std::uint32_t const own_index = own == nullptr ? kMaxThreadSlots : ThreadSlotDoor::slot_of(own).raw();
    std::uint32_t const high_water = thread_slot_table.high_water.load_acquire();
    std::uint32_t live = 0;
    for (std::uint32_t index = 0; index < high_water; ++index) {
        core::Atomic<SlotGenerationWord>& word = thread_slot_table.cells[index].generation;
        Generation const seen = Generation::of_own_word(word.load_acquire());
        seen.try_live().match(
            [&word, &live, index, own_index](core::LiveGeneration<SlotGenerationWord> held) noexcept {
                if (index == own_index) {
                    ++live;
                    return;
                }
                word.store_release(held.ended().raw());
            },
            [] noexcept {});
    }
    thread_slot_table.live_slots.store_release(live);
}

// Ends the process for a refusal of the C library to register the handlers
// of a fork.
[[noreturn]] void refuse_fork_registration(os::Errno error) noexcept {
    core::fatal("the thread slots cannot register their fork hook: the C library refused pthread_atfork with the "
                "error {}.  A child of a fork would keep the slots of threads that it lacks.",
                static_cast<int>(error));
}

// Registers the child hook of a fork one time for the process, before the
// first slot is held.  The first claim registers it, and each other claim
// waits until it is armed, a few stores away.  Each claim arms the fork
// epoch first, so a fork in the middle of the registration raises the epoch
// of its child.  A claim in the child then reads the word of a registration
// that a thread of the parent began, at an older epoch, and makes the
// registration itself.  No slot is held then, because no claim completes
// before the registration.
void register_fork_sweep() noexcept {
    core::Atomic<std::uint64_t>& state = thread_slot_table.fork_sweep;
    if ((state.load_acquire() & kForkSweepPhaseBits) == kForkSweepArmed) return;
    os::arm_fork_epoch().match([](core::Unit) noexcept {},
                               [](os::Errno error) noexcept { refuse_fork_registration(error); });
    for (;;) {
        std::uint64_t const seen = state.load_acquire();
        std::uint64_t const phase = seen & kForkSweepPhaseBits;
        if (phase == kForkSweepArmed) return;
        bool const is_orphaned = phase == kForkSweepArming && (seen >> 2) != os::current_fork_epoch().raw();
        if (phase == kForkSweepUnarmed || is_orphaned) {
            if (state.cas_acq_rel(seen, fork_sweep_word(kForkSweepArming)).is_ok()) break;
            continue;
        }
        CRUCIBLE_SPIN_PAUSE;
    }
    os::register_fork_hooks(os::ForkHooks{.prepare = nullptr, .parent = nullptr, .child = &sweep_slots_in_child})
        .match([](core::Unit) noexcept {}, [](os::Errno error) noexcept { refuse_fork_registration(error); });
    state.store_release(fork_sweep_word(kForkSweepArmed));
}

// Raises the high water of the table past the slot at index.
void raise_high_water(std::uint32_t index) noexcept {
    core::Atomic<std::uint32_t>& high_water = thread_slot_table.high_water;
    std::uint32_t seen = high_water.load_acquire();
    while (seen <= index) {
        if (high_water.cas_acq_rel(seen, index + 1).is_ok()) return;
        seen = high_water.load_acquire();
    }
}

// Makes the slot at index the slot of the calling thread: its block in the
// thread storage, one count of the held slots, and the hook of the end of
// the thread.
SlotBlock* own_slot(std::uint32_t index) noexcept {
    SlotBlock* const block = &thread_slot_blocks[index];
    raise_high_water(index);
    thread_slot_block = block;
    static_cast<void>(thread_slot_table.live_slots.fetch_add_acq_rel(std::uint32_t{1}));
    os::run_at_thread_exit(&release_thread_slot)
        .match([](core::Unit) noexcept {},
               [](os::Errno error) noexcept {
                   core::fatal(
                       "a thread cannot register the end of its slot: the C library refused the hook of the end of "
                       "a thread with the error {}.  The slot would stay held for good.",
                       static_cast<int>(error));
               });
    return block;
}

}  // namespace

SlotBlock* ThreadSlotDoor::claim() noexcept {
    register_fork_sweep();
    for (std::uint32_t index = 0; index < kMaxThreadSlots; ++index) {
        if (try_take(index)) return own_slot(index);
    }
    core::fatal(
        "the process has no free thread slot: each of the {} slots of foundation/ThreadSlot.h has a live thread or "
        "retired.  Raise kMaxThreadSlots, or end threads before new ones start.",
        kMaxThreadSlots);
}

core::Result<ThreadSlot, SlotBindRefusal> ThreadSlotDoor::bind(core::Index<kMaxThreadSlots> index) noexcept {
    if (thread_slot_block != nullptr) return core::err(SlotBindRefusal::already_bound);
    register_fork_sweep();
    std::uint32_t const raw = core::wrapping_narrow<std::uint32_t>(index.raw());
    if (!try_take(raw)) return core::err(SlotBindRefusal::taken);
    return slot_of(own_slot(raw));
}

std::uint32_t ThreadSlotDoor::take_run(std::uint32_t units, std::uint32_t align_units) noexcept {
    std::uint64_t const run = units == 64 ? ~std::uint64_t{0} : (std::uint64_t{1} << units) - 1;
    for (std::uint32_t word = 0; word < kSlotOffsetWords; ++word) {
        core::Atomic<std::uint64_t>& taken = thread_slot_table.taken_units[word];
        std::uint64_t seen = taken.load_acquire();
        std::uint32_t first = 0;
        while (first + units <= 64) {
            std::uint64_t const bits = run << first;
            if ((seen & bits) != 0) {
                first += align_units;
                continue;
            }
            if (taken.cas_acq_rel(seen, seen | bits).is_ok()) {
                return (word * 64 + first) * static_cast<std::uint32_t>(kSlotUnitBytes);
            }
            // Another mint or release changed the word: read it again from
            // its first unit.
            seen = taken.load_acquire();
            first = 0;
        }
    }
    core::fatal(
        "the blocks of the thread slots have no free run of {} bytes at an alignment of {} bytes: offsets hold the "
        "{} bytes of each block.  Release the offsets of objects that ended (release_slot_offset), or raise "
        "kSlotBlockBytes.",
        units * kSlotUnitBytes, align_units * kSlotUnitBytes, kSlotBlockBytes);
}

void ThreadSlotDoor::give_run(std::uint32_t byte_offset, std::uint32_t units) noexcept {
    std::uint32_t const bytes = units * static_cast<std::uint32_t>(kSlotUnitBytes);
    std::uint32_t const high_water = thread_slot_table.high_water.load_acquire();
    // A byte that holds zero keeps its page untouched: the read of a page that
    // no thread wrote maps the zero page, and the first write stays with the
    // owner of the slot.
    for (std::uint32_t slot = 0; slot < high_water; ++slot) {
        unsigned char* const cell = &thread_slot_blocks[slot].bytes[byte_offset];
        for (std::uint32_t at = 0; at < bytes; ++at) {
            if (cell[at] != 0) cell[at] = 0;
        }
    }
    std::uint32_t const unit = byte_offset / static_cast<std::uint32_t>(kSlotUnitBytes);
    std::uint64_t const run = units == 64 ? ~std::uint64_t{0} : (std::uint64_t{1} << units) - 1;
    static_cast<void>(thread_slot_table.taken_units[unit / 64].fetch_and_acq_rel(~(run << (unit % 64))));
}

}  // namespace foundation::detail
