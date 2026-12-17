// The dense slot of a thread of foundation/ThreadSlot.h.
//
//   - A thread keeps one slot: two calls give the same slot, and the key holds
//     the live generation of the slot.
//   - Threads that live at the same time hold different slots, from 1, 8 and
//     64 threads.
//   - The end of a thread frees its slot, and the next thread takes the same
//     slot with a later generation, so the key of the first thread does not
//     match it.
//   - A bind names the slot of a thread before its first use, and refuses a
//     held slot and a thread that holds a slot.
//   - In the child of a fork, the slots of the threads that the child lacks
//     are free, and the slot of the thread that forked stays held.
//   - A full table ends the process in a child with the reason.

#include <foundation/ThreadSlot.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/ThreadTasks.h>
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
    CRUCIBLE_TEST_ASSERT(test, key.slot == first);
    CRUCIBLE_TEST_ASSERT(test, ::foundation::slot_generation(first).try_live().is_some());
    CRUCIBLE_TEST_ASSERT(test, ::foundation::live_thread_slots() >= 1);
    pass(test, "  a_thread_keeps_its_slot: PASSED\n");
}

// The slots that the threads of one round hold at the same time: each thread
// marks its slot and waits for each other thread of the round to mark its
// own, so no thread ends before each slot is marked.
constinit core::Atomic<std::uint32_t> marked{0};
constinit core::Atomic<std::uint32_t> twice{0};
constinit core::Atomic<std::uint32_t> marks[::foundation::kMaxThreadSlots]{};

// The most threads of one call of the counted thread door in this test.
// A count of the threads is below the bound of the index of the count.
inline constexpr std::size_t kMostThreads = ::foundation::kMaxThreadSlots + 2;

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

void live_threads_hold_different_slots(TestRunnerCtx const& test, std::uint32_t threads) {
    marked.store_release(0);
    twice.store_release(0);
    for (core::Atomic<std::uint32_t>& mark : marks)
        mark.store_release(0);
    on_threads(threads, [threads](::fixy::thread::BesideIndex /*index*/) noexcept {
        ThreadSlot const slot = ::foundation::current_thread_slot();
        if (marks[slot.raw()].fetch_add_acq_rel(1) != 0) static_cast<void>(twice.fetch_add_acq_rel(1));
        static_cast<void>(marked.fetch_add_acq_rel(1));
        while (marked.load_acquire() < threads) {
            CRUCIBLE_SPIN_PAUSE;
        }
    });
    CRUCIBLE_TEST_ASSERT(test, twice.load_acquire() == 0);
    pass(test, "  live_threads_hold_different_slots: PASSED\n");
}

void the_end_of_a_thread_frees_its_slot(TestRunnerCtx const& test) {
    ::foundation::ThreadSlotKey const first =
        on_other_thread([] noexcept { return ::foundation::current_thread_slot_key(); });
    CRUCIBLE_TEST_ASSERT(test, ::foundation::slot_generation(first.slot).try_free().is_some());
    ::foundation::ThreadSlotKey const second =
        on_other_thread([] noexcept { return ::foundation::current_thread_slot_key(); });
    CRUCIBLE_TEST_ASSERT(test, second.slot == first.slot);
    CRUCIBLE_TEST_ASSERT(test, second.generation.raw() == first.generation.raw() + 2);
    CRUCIBLE_TEST_ASSERT(test, !(second.generation == first.generation));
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
            // Each thread holds its slot until the claim of the last thread
            // ends the process, so the table is full at that claim.
            on_threads(::foundation::kMaxThreadSlots + 1, [](::fixy::thread::BesideIndex /*index*/) noexcept {
                static_cast<void>(::foundation::current_thread_slot());
                while (true) {
                    CRUCIBLE_SPIN_PAUSE;
                }
            });
        },
        "the process has no free thread slot");
    pass(test, "  a_full_table_ends_the_process: PASSED\n");
}

}  // namespace

int main() {
    TestRunnerCtx const test{::foundation::effects::testing::test()};
    a_thread_keeps_its_slot(test);
    live_threads_hold_different_slots(test, 1);
    live_threads_hold_different_slots(test, 8);
    live_threads_hold_different_slots(test, 64);
    the_end_of_a_thread_frees_its_slot(test);
    a_bind_names_the_slot(test);
    a_child_keeps_only_its_own_slot(test);
    a_full_table_ends_the_process(test);
    pass(test, "test_thread_slot: PASSED\n");
    return 0;
}
