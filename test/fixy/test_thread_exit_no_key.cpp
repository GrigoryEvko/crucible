// The end of a thread in a process with no free thread key (foundation/os/ThreadExit.h).
//
// A start step of this program takes each thread key of the C library before the base asks for one.  So the base
// registers its hooks as destructors of thread storage, until a case gives one key back.
//
//   - A foreign thread and a thread of the thread door give back their heap and their slot at their end, also
//     more threads than the table of the slots holds.  The join of a thread that calls pthread_exit, or that a
//     cancel ends, returns.
//   - The hooks run in the order of their places, and the record runs after them.
//   - A hook runs before the destructor of an older object of the thread.  After a key became free, the next
//     thread gets it, and its hook runs after the object.
//   - A thread that registered a hook with no key and a record with a key runs each of them one time.  A hook
//     that comes between the two calls runs before the record.
//   - The memory helper has no hook of the end of the first thread, so it looks at that thread itself.  A thread that
//     turns the helper off, 2,000 times, waits for no end of a helper for ever.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/GrantKey.h>
#include <fixy/os/MemoryHelper.h>
#include <fixy/os/Process.h>
#include <fixy/os/Sched.h>
#include <fixy/os/ThreadTasks.h>

#include <foundation/AlignedBytes.h>
#include <foundation/Quarantine.h>
#include <foundation/StartOrder.h>
#include <foundation/ThreadSlot.h>
#include <foundation/alloc/Layout.h>
#include <foundation/alloc/Root.h>
#include <foundation/alloc/Spans.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/CallRef.h>
#include <foundation/core/Report.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/PageSource.h>
#include <foundation/os/ThreadExit.h>

#include "../foundation/limited_child.h"

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

namespace alloc = ::foundation::alloc;
namespace core = ::foundation::core;
namespace fp = ::fixy::process;
namespace os = ::foundation::os;
namespace pages = ::fixy::pages;

using ::crucible::test::require_clean_exit;
using ::fixy::TestRunnerCtx;
using ::fixy::check::pass;

[[nodiscard]] constexpr ::fixy::BgLoadCtx grant_setter() noexcept {
    return ::fixy::BgLoadCtx{::foundation::effects::testing::bg()};
}
constexpr fp::WaitLimit kLongestCase{60000};

constexpr auto kBlock = alloc::BlockBytes<64>::constant<256>();

// Takes and gives a block, and claims the slot of the calling thread.
void use_the_base() noexcept {
    if (::foundation::try_mint_aligned_bytes(::foundation::effects::testing::test().alloc, kBlock).is_err())
        core::fatal("the host gives a block");
    static_cast<void>(::foundation::current_thread_slot());
}

// The digits of the runs, the first run as the high digit.
constinit core::Atomic<std::uint32_t> order{0};
void add_digit(std::uint32_t digit) noexcept { order.store_release(order.load_acquire() * 10 + digit); }

void register_first() noexcept {
    os::run_at_thread_exit(os::ThreadExitPlace::first_probe, [] noexcept {
        add_digit(1);
    }).expect("the C library keeps the first hook");
}
void register_second() noexcept {
    os::run_at_thread_exit(os::ThreadExitPlace::second_probe, [] noexcept {
        add_digit(2);
    }).expect("the C library keeps the second hook");
}

struct RecordObject {
    std::uint32_t digit = 0;
};
void call_record(RecordObject const& object) noexcept { add_digit(object.digit); }
constinit RecordObject record_object{.digit = 3};
constexpr core::ErasedCall kRecord = core::ErasedCall::of<&call_record>(record_object);
void register_the_record() noexcept { os::run_last_at_thread_exit(kRecord).expect("the C library keeps the record"); }

// What the object of a thread does at its own end, after its digit.
enum class ObjectEnd : std::uint8_t {
    unused,
    writes_its_digit,
    registers_a_hook
};
struct ThreadObject {
    ObjectEnd end = ObjectEnd::unused;
    ~ThreadObject() {
        if (end == ObjectEnd::unused) return;
        add_digit(9);
        if (end == ObjectEnd::registers_a_hook) register_second();
    }
};
void start_the_object(ObjectEnd end) noexcept {
    thread_local ThreadObject object{};
    object.end = end;
}

}  // namespace

CRUCIBLE_I_KNOW_WHAT_IM_DOING("ORACLE[no-free-thread-key]: the thread keys, a thread, a cancel and pthread_exit of the C library, as a foreign library makes them")
#include <pthread.h>

namespace {

// One key that a case gives back.
::pthread_key_t held_key{};

// The step runs before the step of the key of the base.
[[gnu::constructor(::foundation::start_priority_of(::foundation::StartStep::fork_handlers))]] void
take_each_key() noexcept {
    ::pthread_key_t key{};
    while (::pthread_key_create(&key, nullptr) == 0)
        held_key = key;
}

[[nodiscard]] bool has_a_free_key() noexcept {
    ::pthread_key_t key{};
    if (::pthread_key_create(&key, nullptr) != 0) return false;
    static_cast<void>(::pthread_key_delete(key));
    return true;
}
void give_a_key_back() noexcept { static_cast<void>(::pthread_key_delete(held_key)); }

template <auto Body>
void run_on_foreign_thread() noexcept {
    ::pthread_t thread{};
    auto* const enter = +[](void* /*argument*/) noexcept -> void* {
        Body();
        return nullptr;
    };
    if (::pthread_create(&thread, nullptr, enter, nullptr) != 0) core::fatal("the C library starts no thread");
    static_cast<void>(::pthread_join(thread, nullptr));
}

void call_the_exit_of_a_thread() noexcept { ::pthread_exit(nullptr); }
void meet_a_cancel() noexcept {
    static_cast<void>(::pthread_cancel(::pthread_self()));
    ::pthread_testcancel();
}

}  // namespace
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

namespace {

// Runs body in a child, which starts with no free key.
template <class Body>
void in_a_child(TestRunnerCtx const& test, Body const& body) {
    fp::Child child = fp::spawn_child(test, body).expect("the test starts a child");
    require_clean_exit(test, fp::wait(std::move(child)).expect("the test waits for its child"));
}

template <auto End>
void run_a_door_thread() noexcept {
    ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
    ::fixy::thread::run_joined(bg, ::fixy::thread::ThreadOptions{}, [] noexcept {
        use_the_base();
        End();
    }).expect("the host starts the thread of the test");
}

void each_thread_gives_its_state_back(TestRunnerCtx const& test) {
    in_a_child(test, [&test] noexcept {
        use_the_base();
        std::uint32_t const heaps = alloc::alloc_root_.live_heaps();
        std::uint32_t const slots = ::foundation::live_thread_slots();
        for (std::uint32_t thread = 0; thread < ::foundation::kMaxThreadSlots + 64; ++thread)
            run_on_foreign_thread<&use_the_base>();
        run_a_door_thread<[] noexcept {}>();
        CRUCIBLE_TEST_ASSERT(test, alloc::alloc_root_.live_heaps() == heaps);
        // The heap of a door thread ends only after a body that returns.
        run_a_door_thread<&call_the_exit_of_a_thread>();
        run_a_door_thread<&meet_a_cancel>();
        CRUCIBLE_TEST_ASSERT(test, ::foundation::live_thread_slots() == slots);
        CRUCIBLE_TEST_ASSERT(test, ::foundation::refused_slot_ends() == 0 && !has_a_free_key());
    });
    pass(test, "  each_thread_gives_its_state_back: PASSED\n");
}

void hooks_run_by_place_and_the_record_last(TestRunnerCtx const& test) {
    in_a_child(test, [&test] noexcept {
        run_on_foreign_thread<[] noexcept {
            register_second();
            register_the_record();
            register_first();
        }>();
        CRUCIBLE_TEST_ASSERT(test, order.load_acquire() == 123);
    });
    pass(test, "  hooks_run_by_place_and_the_record_last: PASSED\n");
}

void the_next_thread_gets_a_free_key(TestRunnerCtx const& test) {
    in_a_child(test, [&test] noexcept {
        constexpr auto kObjectThenHook = [] noexcept {
            start_the_object(ObjectEnd::writes_its_digit);
            register_first();
        };
        run_on_foreign_thread<kObjectThenHook>();
        CRUCIBLE_TEST_ASSERT(test, order.load_acquire() == 19);
        order.store_release(0);
        give_a_key_back();
        run_on_foreign_thread<kObjectThenHook>();
        CRUCIBLE_TEST_ASSERT(test, order.load_acquire() == 91 && !has_a_free_key());
    });
    pass(test, "  the_next_thread_gets_a_free_key: PASSED\n");
}

void a_thread_of_two_doors_runs_each_hook_one_time(TestRunnerCtx const& test) {
    in_a_child(test, [&test] noexcept {
        run_on_foreign_thread<[] noexcept {
            start_the_object(ObjectEnd::registers_a_hook);
            register_first();
            give_a_key_back();
            register_the_record();
        }>();
        CRUCIBLE_TEST_ASSERT(test, order.load_acquire() == 1923);
    });
    pass(test, "  a_thread_of_two_doors_runs_each_hook_one_time: PASSED\n");
}

// Pins the calling thread to the CPU on which it runs, until its process ends.
void pin_to_one_cpu() noexcept {
    namespace sc = ::fixy::atom::syscall;
    ::fixy::CpuIndex const here = ::fixy::sched::read_current_cpu(grant_setter()).expect("the kernel gives the CPU");
    ::fixy::sched::apply_affinity_to_cpu(grant_setter(),
                                         ::fixy::mint_grant_key<sc::SyscallId::sched_getaffinity>(grant_setter()),
                                         ::fixy::mint_grant_key<sc::SyscallId::sched_setaffinity>(grant_setter()), here)
        .expect("the thread can use the CPU on which it runs")
        .keep();
}

// Starts the helper with a take past the limit and turns it off, again and again.
void change_the_setting() noexcept {
    constexpr ::fixy::ByteCount kPastTheLimit{std::size_t{12} << 20};
    static_assert(kPastTheLimit > pages::kHelperStartBytes);
    // A round needs about 20 ms under ThreadSanitizer.
#if defined(__SANITIZE_THREAD__)
    constexpr std::uint32_t kRounds = 100;
#else
    constexpr std::uint32_t kRounds = 2000;
#endif
    for (std::uint32_t round = 0; round < kRounds; ++round) {
        pages::set_memory_helper(grant_setter(), pages::MemoryHelper::on);
        static_cast<void>(alloc::mint_node_span(::foundation::effects::testing::test().alloc,
                                                alloc::SpanRequest{kPastTheLimit, os::Placement{}})
                              .expect("the host maps a span of the test"));
        pages::set_memory_helper(grant_setter(), pages::MemoryHelper::off);
    }
}

// No hook watches the end of the first thread here, so the helper looks at that thread itself (the first thread of
// fixy/os/MemoryHelper.h).  The thread that turns the helper off joins it while the helper still runs its last code.
// On one CPU, that thread runs as soon as the helper wakes it, so the rounds meet that time.  The helper of a child
// has the CPUs of the child at the fork, and the parent ends a child that waits for ever.
void a_setting_meets_the_end_of_a_helper(TestRunnerCtx const& test) {
    in_a_child(test, [&test] noexcept {
        pin_to_one_cpu();
        fp::Child child = fp::spawn_child(test, &change_the_setting).expect("the test starts a child");
        require_clean_exit(test,
                           fp::wait_within(std::move(child), kLongestCase).expect("the test waits for its child"));
    });
    pass(test, "  a_setting_meets_the_end_of_a_helper: PASSED\n");
}

}  // namespace

int main() {
    TestRunnerCtx const test{::foundation::effects::testing::test()};
    CRUCIBLE_TEST_ASSERT(test, !has_a_free_key());
    each_thread_gives_its_state_back(test);
    hooks_run_by_place_and_the_record_last(test);
    the_next_thread_gets_a_free_key(test);
    a_thread_of_two_doors_runs_each_hook_one_time(test);
    a_setting_meets_the_end_of_a_helper(test);
    pass(test, "test_thread_exit_no_key: PASSED\n");
    return 0;
}
