// The cold doors of the dense slot of a thread (foundation/ThreadSlot.h): the
// claim of a slot, the end of a slot at the end of its thread, and the sweep
// of the slots in the child of a fork.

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

// The child hook of a fork (the fork).  It runs on the one thread of the
// child, so no claim races with it.  Linear in the slots.
void sweep_slots_in_child() noexcept {
    SlotBlock const* const own = thread_slot_block;
    std::uint32_t const own_index = own == nullptr ? kMaxThreadSlots : ThreadSlotDoor::slot_of(own).raw();
    std::uint32_t live = 0;
    for (std::uint32_t index = 0; index < kMaxThreadSlots; ++index) {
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

// Registers the child hook of a fork one time for the process.
void register_fork_sweep() noexcept {
    core::Atomic<std::uint32_t>& flag = thread_slot_table.has_fork_hook;
    if (flag.load_acquire() != 0) return;
    if (flag.cas_acq_rel(std::uint32_t{0}, std::uint32_t{1}).is_err()) return;
    os::register_fork_hooks(os::ForkHooks{.prepare = nullptr, .parent = nullptr, .child = &sweep_slots_in_child})
        .match([](core::Unit) noexcept {},
               [](os::Errno error) noexcept {
                   core::fatal("the thread slots cannot register their fork hook: the C library refused pthread_atfork "
                               "with the error {}.  A child of a fork would keep the slots of threads that it lacks.",
                               static_cast<int>(error));
               });
}

// Makes the slot at index the slot of the calling thread: its block in the
// thread storage, one count of the held slots, and the hook of the end of
// the thread.
SlotBlock* own_slot(std::uint32_t index) noexcept {
    SlotBlock* const block = &thread_slot_blocks[index];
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
    std::uint32_t const raw = static_cast<std::uint32_t>(index.raw());
    if (!try_take(raw)) return core::err(SlotBindRefusal::taken);
    return slot_of(own_slot(raw));
}

}  // namespace foundation::detail
