// The dense slot of a thread of foundation/ThreadSlot.h.
//
//   - A thread keeps one slot: two calls give the same slot, and the key holds
//     the live generation of the slot.
//   - Threads that live at the same time hold different slots: 1 and 8
//     threads that claim at the same time, and a chain of 64 threads that
//     each wait in the join of the next one.
//   - The end of a thread frees its slot, and the next thread takes the same
//     slot with a later generation, so the key of the first thread does not
//     match it.
//   - A bind names the slot of a thread before its first use, and refuses a
//     held slot and a thread that holds a slot.
//   - In the child of a fork, the slots of the threads that the child lacks
//     are free, and the slot of the thread that forked stays held.
//   - A full table ends the process in a child with the reason.
//   - Offsets hold disjoint runs at the alignment of their cells, and a new
//     cell holds T{}.  Each thread writes its own cell, and the next owner of
//     a slot reads the value of the last owner.  A release zeroes the cell in
//     each block, and the next mint takes the run again.  A child of a fork
//     keeps its own cell, and the cell of a slot that it freed keeps its
//     value in the sum over the slots.  A full map ends the process in a
//     child with the reason.

#include <foundation/ThreadSlot.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/SlotCell.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Report.h>
#include <foundation/effects/Effect.h>

#include <cstdint>
#include <utility>

namespace {

namespace core = ::foundation::core;

using ::fixy::TestRunnerCtx;
using ::fixy::check::pass;
using ::foundation::ThreadSlot;

// Runs body on a thread of the thread door, which the call joins, and gives
// the result of body.
template <class Body>
auto on_other_thread(Body body) {
    ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
    auto [result] = ::fixy::thread::run_joined(bg, ::fixy::thread::ThreadOptions{}, std::move(body))
                        .expect("the host starts the thread of the test");
    return result;
}

void a_thread_keeps_its_slot(TestRunnerCtx const& test) {
    ThreadSlot const first = ::foundation::current_thread_slot();
    ThreadSlot const second = ::foundation::current_thread_slot();
    CRUCIBLE_TEST_ASSERT(test, first == second);
    ::foundation::ThreadSlotKey const key = ::foundation::current_thread_slot_key();
    CRUCIBLE_TEST_ASSERT(test, key.slot() == first);
    CRUCIBLE_TEST_ASSERT(test, ::foundation::slot_generation(first).try_live().is_some());
    CRUCIBLE_TEST_ASSERT(test, ::foundation::live_thread_slots() >= 1);
    pass(test, "  a_thread_keeps_its_slot: PASSED\n");
}

// The count of the threads of one round that marked their slot, and the
// count of the marks of a slot that a thread of the round marked before.
constinit core::Atomic<std::uint32_t> marked{0};
constinit core::Atomic<std::uint32_t> twice{0};

// The bound of the index of a count of the threads of one call of the counted
// thread door in this test: at most 8 threads.
inline constexpr std::size_t kMostThreads = 8 + 1;

// Runs body on count threads of the counted thread door beside the calling
// thread, and joins them.  Each thread takes a stack of 256 KiB, so a call of
// many threads stays small.
template <class Body>
void on_threads(std::uint32_t count, Body body) {
    ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
    ::fixy::thread::ThreadOptions options{};
    options.stack_bytes = std::size_t{256} * 1024;
    static_cast<void>(::fixy::thread::run_beside_each(bg, options,
                                                      core::Index<kMostThreads>::check(count).expect(
                                                          "the count of the threads is below the bound of the test"),
                                                      std::move(body), [] noexcept {})
                          .expect("the host starts the threads of the test"));
}

// The slots that the threads of one round hold at the same time: each thread
// marks its slot and waits for each other thread of the round to mark its
// own, so no thread ends before each slot is marked.
void live_threads_hold_different_slots(TestRunnerCtx const& test, std::uint32_t threads) {
    marked.store_release(0);
    twice.store_release(0);
    ::fixy::FixedArray<core::Atomic<std::uint32_t>, ::foundation::kMaxThreadSlots> marks{};
    on_threads(threads, [threads, &marks](::fixy::thread::BesideIndex /*index*/) noexcept {
        ThreadSlot const slot = ::foundation::current_thread_slot();
        std::uint32_t const before = marks.with_element(
            slot.index(), [](core::Atomic<std::uint32_t>& mark) noexcept { return mark.fetch_add_acq_rel(1); });
        if (before != 0) static_cast<void>(twice.fetch_add_acq_rel(1));
        static_cast<void>(marked.fetch_add_acq_rel(1));
        while (marked.load_acquire() < threads) {
            CRUCIBLE_SPIN_PAUSE;
        }
    });
    CRUCIBLE_TEST_ASSERT(test, twice.load_acquire() == 0);
    pass(test, "  live_threads_hold_different_slots: PASSED\n");
}

// Starts a chain of count threads.  Each thread of the chain claims its slot,
// gives it to mark, then starts the next thread and waits in its join.  So
// each thread of the chain holds its slot while each later thread claims,
// and no thread of the chain spins: a chain of many threads costs no CPU
// under a sanitizer or a loaded host.  Linear in count.
template <class Mark>
void run_chain(std::uint32_t count, Mark const& mark) noexcept {
    if (count == 0) return;
    ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
    ::fixy::thread::ThreadOptions options{};
    options.stack_bytes = std::size_t{256} * 1024;
    static_cast<void>(::fixy::thread::run_joined(bg, options, [count, &mark] noexcept {
                          mark(::foundation::current_thread_slot());
                          run_chain(count - 1, mark);
                      }).expect("the host starts the next thread of the chain"));
}

// The 64 threads of a chain live at the same time, and each holds a slot of
// its own.
void threads_of_a_chain_hold_different_slots(TestRunnerCtx const& test) {
    ::fixy::FixedArray<core::Atomic<std::uint32_t>, ::foundation::kMaxThreadSlots> marks{};
    core::Atomic<std::uint32_t> held_twice{0};
    run_chain(64, [&marks, &held_twice](ThreadSlot slot) noexcept {
        std::uint32_t const before = marks.with_element(
            slot.index(), [](core::Atomic<std::uint32_t>& mark) noexcept { return mark.fetch_add_acq_rel(1); });
        if (before != 0) static_cast<void>(held_twice.fetch_add_acq_rel(1));
    });
    CRUCIBLE_TEST_ASSERT(test, held_twice.load_acquire() == 0);
    pass(test, "  threads_of_a_chain_hold_different_slots: PASSED\n");
}

void the_end_of_a_thread_frees_its_slot(TestRunnerCtx const& test) {
    ::foundation::ThreadSlotKey const first =
        on_other_thread([] noexcept { return ::foundation::current_thread_slot_key(); });
    CRUCIBLE_TEST_ASSERT(test, ::foundation::slot_generation(first.slot()).try_free().is_some());
    ::foundation::ThreadSlotKey const second =
        on_other_thread([] noexcept { return ::foundation::current_thread_slot_key(); });
    CRUCIBLE_TEST_ASSERT(test, second.slot() == first.slot());
    CRUCIBLE_TEST_ASSERT(test, second.generation().raw() == first.generation().raw() + 2);
    CRUCIBLE_TEST_ASSERT(test, !(second.generation() == first.generation()));
    pass(test, "  the_end_of_a_thread_frees_its_slot: PASSED\n");
}

void a_bind_names_the_slot(TestRunnerCtx const& test) {
    auto const high = core::Index<::foundation::kMaxThreadSlots>::check(::foundation::kMaxThreadSlots - 1)
                          .expect("the last slot is below the count");
    bool const is_named = on_other_thread([high] noexcept {
        return ::foundation::bind_thread_slot(high).is_ok_and([high](ThreadSlot slot) noexcept {
            return slot.index() == high;
        }) && ::foundation::current_thread_slot().index() == high
            && ::foundation::bind_thread_slot(high).err() == core::some(::foundation::SlotBindRefusal::already_bound);
    });
    CRUCIBLE_TEST_ASSERT(test, is_named);
    auto const own = ::foundation::current_thread_slot().index();
    bool const is_refused = on_other_thread([own] noexcept {
        return ::foundation::bind_thread_slot(own).err() == core::some(::foundation::SlotBindRefusal::taken);
    });
    CRUCIBLE_TEST_ASSERT(test, is_refused);
    pass(test, "  a_bind_names_the_slot: PASSED\n");
}

void a_child_keeps_only_its_own_slot(TestRunnerCtx const& test) {
    ThreadSlot const own = ::foundation::current_thread_slot();
    ::fixy::check::expect_dies(
        test,
        [own] noexcept {
            core::fatal("the child holds {} slots, its own slot is {}", ::foundation::live_thread_slots(),
                        ::foundation::slot_generation(own).try_live().is_some() ? core::TextView{"held"}
                                                                                : core::TextView{"free"});
        },
        "the child holds 1 slots, its own slot is held");
    pass(test, "  a_child_keeps_only_its_own_slot: PASSED\n");
}

void a_full_table_ends_the_process(TestRunnerCtx const& test) {
    ::fixy::check::expect_dies(
        test,
        [] noexcept {
            // Each thread of the chain holds its slot while the next one
            // claims, so the table is full at the claim of the last thread.
            run_chain(::foundation::kMaxThreadSlots + 1, [](ThreadSlot /*slot*/) noexcept {});
        },
        "the process has no free thread slot");
    pass(test, "  a_full_table_ends_the_process: PASSED\n");
}

// A cell of one cache line, at the largest alignment of a cell.
struct alignas(64) LineCell {
    ::fixy::FixedArray<std::uint64_t, 8> words{};
};

// A new cell holds zero bytes, so a cell takes no enumeration that does not name zero.
enum class StartsAtOne : std::uint8_t {
    first = 1,
    second = 2
};
static_assert(::foundation::SlotCell<LineCell> && !::foundation::SlotCell<StartsAtOne>);

// The offset of a counter of the tests of the cells.
using CounterOffset = ::foundation::SlotOffset<std::uint64_t>;

void offsets_hold_disjoint_aligned_runs(TestRunnerCtx const& test, CounterOffset const& counter) {
    ::foundation::SlotOffset<std::uint64_t> const word = ::foundation::mint_slot_offset<std::uint64_t>();
    ::foundation::SlotOffset<LineCell> const line = ::foundation::mint_slot_offset<LineCell>();
    std::uint32_t const counter_at = counter.byte_offset();
    CRUCIBLE_TEST_ASSERT(test, word.byte_offset() % 8 == 0 && line.byte_offset() % 64 == 0);
    CRUCIBLE_TEST_ASSERT(test, word.byte_offset() != counter_at);
    CRUCIBLE_TEST_ASSERT(test, line.byte_offset() + 64 <= counter_at || counter_at + 8 <= line.byte_offset());
    CRUCIBLE_TEST_ASSERT(test,
                         line.byte_offset() + 64 <= word.byte_offset() || word.byte_offset() + 8 <= line.byte_offset());
    // A new cell holds T{}, and a write of one cell leaves each other cell.
    CRUCIBLE_TEST_ASSERT(test, ::foundation::own_slot_cell(word) == 0);
    CRUCIBLE_TEST_ASSERT(test, ::foundation::own_slot_cell(line).words.at(core::index<7>()) == 0);
    ::foundation::own_slot_cell(word) = 41;
    ::foundation::own_slot_cell(line).words.set(core::index<7>(), std::uint64_t{43});
    ::foundation::own_slot_cell(counter) = 47;
    CRUCIBLE_TEST_ASSERT(test, ::foundation::own_slot_cell(word) == 41);
    CRUCIBLE_TEST_ASSERT(test, ::foundation::own_slot_cell(line).words.at(core::index<7>()) == 43);
    CRUCIBLE_TEST_ASSERT(test, ::foundation::own_slot_cell(counter) == 47);
    pass(test, "  offsets_hold_disjoint_aligned_runs: PASSED\n");
}

// What a thread saw in its own cell of the counter, and its slot.
struct SeenCell {
    std::uint32_t slot = 0;
    std::uint64_t value = 0;
};

void each_thread_writes_its_own_cell(TestRunnerCtx const& test, CounterOffset const& counter) {
    ::foundation::own_slot_cell(counter) = 5;
    SeenCell const first = on_other_thread([&counter] noexcept {
        std::uint64_t& cell = ::foundation::own_slot_cell(counter);
        SeenCell const seen{.slot = ::foundation::current_thread_slot().raw(), .value = cell};
        cell = 9;
        return seen;
    });
    CRUCIBLE_TEST_ASSERT(test, ::foundation::own_slot_cell(counter) == 5);
    // The next thread takes the slot of the first one, and reads the value
    // that the first one left in the cell.
    SeenCell const second = on_other_thread([&counter] noexcept {
        return SeenCell{.slot = ::foundation::current_thread_slot().raw(),
                        .value = ::foundation::own_slot_cell(counter)};
    });
    CRUCIBLE_TEST_ASSERT(test, first.slot == second.slot);
    CRUCIBLE_TEST_ASSERT(test, first.value == 0 && second.value == 9);
    pass(test, "  each_thread_writes_its_own_cell: PASSED\n");
}

// The place of the run of an offset that ended, and the slot of the other thread
// that wrote its cell.
struct EndedOffset {
    std::uint32_t byte_offset = 0;
    std::uint32_t other_slot = 0;
};

// Writes the cell of a new offset on this thread and on another one, and ends the
// offset.
[[nodiscard]] EndedOffset end_a_written_offset() noexcept {
    ::foundation::SlotOffset<std::uint64_t> const written = ::foundation::mint_slot_offset<std::uint64_t>();
    ::foundation::own_slot_cell(written) = 6;
    std::uint32_t const other_slot = on_other_thread([&written] noexcept {
        ::foundation::own_slot_cell(written) = 8;
        return ::foundation::current_thread_slot().raw();
    });
    return EndedOffset{.byte_offset = written.byte_offset(), .other_slot = other_slot};
}

// The end of an offset gives its run back with zeros in each block, so the next
// mint takes the same run and reads zeros.  Each local offset thus ends with no
// leak of its run.
void the_end_of_an_offset_zeroes_each_cell(TestRunnerCtx const& test) {
    EndedOffset const ended = end_a_written_offset();
    ::foundation::SlotOffset<std::uint64_t> const again = ::foundation::mint_slot_offset<std::uint64_t>();
    CRUCIBLE_TEST_ASSERT(test, again.byte_offset() == ended.byte_offset);
    CRUCIBLE_TEST_ASSERT(test, ::foundation::own_slot_cell(again) == 0);
    SeenCell const seen = on_other_thread([&again] noexcept {
        return SeenCell{.slot = ::foundation::current_thread_slot().raw(), .value = ::foundation::own_slot_cell(again)};
    });
    CRUCIBLE_TEST_ASSERT(test, seen.slot == ended.other_slot && seen.value == 0);
    pass(test, "  the_end_of_an_offset_zeroes_each_cell: PASSED\n");
}

// The slot of the holder thread of the fork test, and the flags of the holder.
constinit core::Atomic<std::uint32_t> holder_slot{0};
constinit core::Atomic<std::uint32_t> is_holder_ready{0};
constinit core::Atomic<std::uint32_t> may_holder_end{0};

// The cells of the fork offset that a child reads: the cell of the slot of
// the holder, and the sum over the slots that a thread ever held.  The child
// that reads them has one thread, so no write races the read.
struct ForkCells {
    std::uint64_t holder = 0;
    std::uint64_t sum = 0;
};

[[nodiscard]] ForkCells read_fork_cells(CounterOffset const& offset, std::uint32_t holder) noexcept {
    ForkCells cells{};
    std::uint32_t slot = 0;
    ::foundation::for_each_slot_word(offset, [&cells, &slot, holder](std::uint64_t cell) noexcept {
        if (slot == holder) cells.holder = cell;
        cells.sum += cell;
        ++slot;
    });
    return cells;
}

// A holder thread writes 9 in its cell and holds its slot while a forker
// thread writes 5 in its own cell and forks.  The child keeps only the slot
// of the forker and its cell.  The slot of the holder is free there, and its
// cell keeps 9, so the sum over the slots is 14.  The next owner of a slot
// reads the cell of the slot (each_thread_writes_its_own_cell), so it reads
// 9.  The child starts no thread: ThreadSanitizer refuses a start after a
// fork of a process with threads.
void a_child_keeps_the_cells_of_each_slot(TestRunnerCtx const& test) {
    CounterOffset const offset = ::foundation::mint_slot_offset<std::uint64_t>();
    auto holder = [&offset] noexcept {
        ::foundation::own_slot_cell(offset) = 9;
        holder_slot.store_release(::foundation::current_thread_slot().raw());
        is_holder_ready.store_release(1U);
        while (may_holder_end.load_acquire() == 0U) {
            CRUCIBLE_SPIN_PAUSE;
        }
    };
    auto forker = [&offset] noexcept {
        ::foundation::own_slot_cell(offset) = 5;
        while (is_holder_ready.load_acquire() == 0U) {
            CRUCIBLE_SPIN_PAUSE;
        }
        TestRunnerCtx const fork_test{::foundation::effects::testing::test()};
        ::fixy::check::expect_dies(
            fork_test,
            [&offset] noexcept {
                std::uint32_t const holder_index = holder_slot.load_acquire();
                auto const held = core::Index<::foundation::kMaxThreadSlots>::check(holder_index)
                                      .expect("the holder holds a slot of the table");
                bool const is_holder_free = ::foundation::slot_generation_at(held).try_free().is_some();
                std::uint64_t const own = ::foundation::own_slot_cell(offset);
                ForkCells const cells = read_fork_cells(offset, holder_index);
                core::fatal("the child holds {} slots, the slot of the holder is {}, its own cell holds {}, the cell "
                            "of the holder holds {}, and the sum is {}",
                            ::foundation::live_thread_slots(),
                            is_holder_free ? core::TextView{"free"} : core::TextView{"held"}, own, cells.holder,
                            cells.sum);
            },
            "the child holds 1 slots, the slot of the holder is free, its own cell holds 5, the cell of the holder "
            "holds 9, and the sum is 14");
        may_holder_end.store_release(1U);
    };
    ::fixy::thread::run_joined_raw_probe(::fixy::BgLoadCtx{::foundation::effects::testing::bg()}, test,
                                         "the offset of the cells and the flags of the holder are the state of the run",
                                         ::fixy::thread::ThreadOptions{}, std::move(holder), std::move(forker))
        .expect("the thread door starts the holder and the forker");
    pass(test, "  a_child_keeps_the_cells_of_each_slot: PASSED\n");
}

// Holds count offsets at one time, one in each call.  Complexity: count frames.
void hold_offsets(std::uint32_t count) noexcept {
    if (count == 0) return;
    CounterOffset const held = ::foundation::mint_slot_offset<std::uint64_t>();
    hold_offsets(count - 1);
}

// More mints than the map has units pass when each offset ends before the next
// mint, and they end the process when each offset lives.
void only_live_offsets_fill_the_map(TestRunnerCtx const& test) {
    constexpr std::uint32_t kMoreThanTheMap = ::foundation::kSlotBlockBytes / ::foundation::kSlotUnitBytes + 1;
    for (std::uint32_t mint = 0; mint < kMoreThanTheMap; ++mint) {
        CounterOffset const ends_here = ::foundation::mint_slot_offset<std::uint64_t>();
        ::foundation::own_slot_cell(ends_here) = 1;
    }
    ::fixy::check::expect_dies(
        test, [] noexcept { hold_offsets(kMoreThanTheMap); },
        "the blocks of the thread slots have no free run of 8 bytes");
    pass(test, "  only_live_offsets_fill_the_map: PASSED\n");
}

}  // namespace

int main() {
    TestRunnerCtx const test{::foundation::effects::testing::test()};
    a_thread_keeps_its_slot(test);
    live_threads_hold_different_slots(test, 1);
    live_threads_hold_different_slots(test, 8);
    threads_of_a_chain_hold_different_slots(test);
    the_end_of_a_thread_frees_its_slot(test);
    a_bind_names_the_slot(test);
    a_child_keeps_only_its_own_slot(test);
    a_full_table_ends_the_process(test);
    CounterOffset const counter = ::foundation::mint_slot_offset<std::uint64_t>();
    offsets_hold_disjoint_aligned_runs(test, counter);
    each_thread_writes_its_own_cell(test, counter);
    the_end_of_an_offset_zeroes_each_cell(test);
    a_child_keeps_the_cells_of_each_slot(test);
    only_live_offsets_fill_the_map(test);
    pass(test, "test_thread_slot: PASSED\n");
    return 0;
}
