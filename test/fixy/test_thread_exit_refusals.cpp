// The end of a thread when the C library refuses its hooks (foundation/os/ThreadExit.h), and at the limits of
// the process.
//
// Two programs come from this file.  The first one takes no thread key before the base, so the key of the base
// has a low index and the C library needs no memory for its value.  The second one takes kKeysBefore keys in a
// start step before the base, so the C library allocates at the first registration of each thread.
//
// The linker option --wrap sends each pthread_setspecific of the base to a wrapper, which gives ENOMEM for the
// calls that a case names, as the C library does for a high key.
//
//   - A foreign thread at the most mappings of the process, and at the limit of its address space, releases a
//     block of another thread, takes a block with a door that can fail, and claims a thread slot.  No step ends
//     the process, and the released block comes home.
//   - A thread of the thread door whose registrations the C library refuses, all of them or the first ones: each
//     hook runs one time, the slot is free after the join, and no hook touches memory of the joiner after it.
//     The joiner writes that memory with a plain store, so ThreadSanitizer sees such a hook.
//   - A thread of the thread door that a late cancel meets, that calls pthread_exit, or that a cancel ends in
//     its body: the join returns, also when the C library refused each registration.  The memory of the signal
//     stack of the thread is free after the join.
//   - A start of the thread door at the most mappings, and at the limit of the address space, gives enomem, and no
//     body of the call runs.  The C library has the stacks of earlier threads, so only the memory of the signal
//     stack needs a mapping.  With room for one signal stack, a start of two threads ends the first one with no
//     task, and a start of one thread then works.
//   - A refused record gives enomem.  The thread then runs its hooks first and calls its record last.
//   - A thread with no heap gives a block back through each door of a release.  An address outside the window, and
//     a release in a process whose allocator did not start, end the process with their text.
//   - A child of _Fork, which runs no fork hook, releases a block of a heap that the first repair sealed:
//       - A thread that forked with a heap drops the block of a thread that the child lacks, and counts it.
//       - A thread that forked with no heap cannot know whose heap lives.  Its release goes on with no count.
//       - The new thread of a child repairs first, and it releases a block of the thread that forked.  That
//         thread gets the block back at its next tick.
//   - A foreign thread whose hooks the C library refuses keeps its slot, and the count tells it.  A later
//     registration that succeeds covers the slot too.  A child of a fork gets the slot back.
//   - The session watch follows such an ended thread only when it ended inside a wait.
//   - A destructor of another thread key takes and gives a block in each round of the C library.  The hooks
//     rest, and only a heap of the last round after the hook stays held.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/Process.h>
#include <fixy/os/SignalTesting.h>
#include <fixy/os/ThreadTasks.h>
#include <fixy/session/Entry.h>
#include <fixy/session/Watch.h>

#include <foundation/AlignedBytes.h>
#include <foundation/Platform.h>
#include <foundation/Quarantine.h>
#include <foundation/StartOrder.h>
#include <foundation/ThreadSlot.h>
#include <foundation/alloc/HeapState.h>
#include <foundation/alloc/Layout.h>
#include <foundation/alloc/Outbox.h>
#include <foundation/alloc/Root.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Report.h>
#include <foundation/effects/Effect.h>
#include <foundation/heap/RawHeap.h>
#include <foundation/os/GuardedRegion.h>
#include <foundation/os/SignalDoor.h>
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
namespace s = ::fixy::session;
namespace w = ::fixy::session::watch;

using ::crucible::test::require_clean_exit;
using ::crucible::test::require_death;
using ::fixy::TestRunnerCtx;
using ::fixy::check::expect_dies;
using ::fixy::check::pass;

// The thread keys that the process takes before the base makes its own one.
#if !defined(CRUCIBLE_TEST_KEYS_BEFORE)
#error "test/fixy/CMakeLists.txt gives CRUCIBLE_TEST_KEYS_BEFORE to each program of this file"
#endif
constexpr std::uint32_t kKeysBefore = CRUCIBLE_TEST_KEYS_BEFORE;
// The keys whose values the C library holds inside the record of a thread.
constexpr std::uint32_t kKeysInTheThread = 32;
constexpr bool kIsHighKey = kKeysBefore >= kKeysInTheThread;

// A sanitizer keeps memory of its own for the allocations of the C library, and it ends the process when it gets
// no mapping.  So the cases at the real limits run with no sanitizer.
#if defined(__SANITIZE_ADDRESS__) || defined(__SANITIZE_THREAD__)
constexpr bool kHasSanitizer = true;
#else
constexpr bool kHasSanitizer = false;
#endif
// ThreadSanitizer ends its state of a thread in the last round of the destructors, so no code with instrumentation
// can run there.  A use of the base after its hook brings the hook into the next round.  So the last use of the test
// is two rounds before the end.
//
// ThreadSanitizer also keeps a trace of the events of each thread.  It ends the process when it gets no mapping for the
// next part of a trace, which the count of the events decides.  So no case runs code with instrumentation at a limit of
// the address space.
#if defined(__SANITIZE_THREAD__)
constexpr std::uint32_t kRoundsOfTest = os::kThreadExitRounds - 2;
constexpr bool kHasTraces = true;
#else
constexpr std::uint32_t kRoundsOfTest = os::kThreadExitRounds;
constexpr bool kHasTraces = false;
#endif

// qemu-user takes a limit of the address space and ignores it.
constexpr bool kIsUnderEmulator = CRUCIBLE_TEST_UNDER_EMULATOR != 0;

// The refusals: the wrapper lets the first ones pass, and then it refuses a count of calls.
constinit core::Atomic<std::uint32_t> calls_to_pass{0};
constinit core::Atomic<std::uint32_t> calls_to_refuse{0};
constexpr std::uint32_t kEachCall = 0xFFFFFFFFU;

void refuse_calls(std::uint32_t passed, std::uint32_t refused) noexcept {
    calls_to_pass.store_release(passed);
    calls_to_refuse.store_release(refused);
}

// Counts one call down.  Only one thread of a case registers at a time.
[[nodiscard]] bool takes_one(core::Atomic<std::uint32_t>& calls) noexcept {
    std::uint32_t const left = calls.load_acquire();
    if (left == 0) return false;
    if (left != kEachCall) calls.store_release(left - 1);
    return true;
}
[[nodiscard]] bool is_refused() noexcept { return !takes_one(calls_to_pass) && takes_one(calls_to_refuse); }

using SlotBytes = alloc::BlockBytes<64>;
constexpr auto kBlock = SlotBytes::constant<256>();

[[nodiscard]] core::Alloc alloc_of_test() noexcept { return ::foundation::effects::testing::test().alloc; }

// A take with the door that can fail, and the release of its block.  False for a refusal.
[[nodiscard]] bool takes_a_block() noexcept {
    return ::foundation::try_mint_aligned_bytes(alloc_of_test(), kBlock).is_ok();
}

// The slots that the heap of the calling thread counts as taken, after it took back each block that came home.
[[nodiscard]] std::size_t taken_slots_of_caller() noexcept {
    alloc::HeapState& heap = alloc::current_heap();
    heap.flush_bins();
    return heap.census().taken_slots().raw();
}

// What a foreign thread did.  The join of the thread orders its writes before each read of the test.
struct ForeignSteps {
    bool has_taken = false;
    bool has_registered = false;
    bool is_record_short_of_memory = false;
};
constinit ForeignSteps steps{};

// The block of the main thread that a foreign thread releases, as its address.
constexpr alloc::SizeClass kClassOfMessage = alloc::SizeClass::constant<4>();
constinit alloc::AddressWord message{};
// An address in the first pages of the process, where no window of an allocator lies.
constexpr alloc::AddressWord kAddressOfNoWindow{std::uint64_t{1} << 12};

void take_the_message() noexcept {
    message = ::foundation::heap::RawHeap::allocate(::foundation::effects::testing::test(),
                                                    alloc::thread_heap(alloc_of_test()), kClassOfMessage);
}
void release_the_message() noexcept {
    ::foundation::heap::RawHeap::release_any(::foundation::effects::testing::test(), alloc::current_heap(),
                                             kClassOfMessage, message);
}
// The release of a block that the caller holds for one of its own heap, which it does not have.
void release_the_message_as_an_own_block() noexcept {
    ::foundation::heap::RawHeap::release(::foundation::effects::testing::test(), alloc::current_heap(), kClassOfMessage,
                                         message);
}

// The two states of the thread at a limit: it runs, and the limit is there.
constinit core::Atomic<std::uint32_t> is_thread_ready{0};
constinit core::Atomic<std::uint32_t> is_limit_set{0};

void wait_for(core::Atomic<std::uint32_t> const& word) noexcept {
    while (word.load_acquire() == 0)
        CRUCIBLE_SPIN_PAUSE;
}

void use_the_base_at_the_limit() noexcept {
    is_thread_ready.store_release(1);
    wait_for(is_limit_set);
    release_the_message();
    steps.has_taken = takes_a_block();
    static_cast<void>(::foundation::current_thread_slot());
}

void claim_a_slot() noexcept { static_cast<void>(::foundation::current_thread_slot()); }

// The first registration of the thread is the one of the slot, and the claim of the heap comes after it.
void claim_a_slot_and_then_a_heap() noexcept {
    claim_a_slot();
    steps.has_taken = takes_a_block();
}

// The digits of the runs, the first run as the high digit.
constinit core::Atomic<std::uint32_t> order{0};
void add_digit(std::uint32_t digit) noexcept { order.store_release(order.load_acquire() * 10 + digit); }

struct RecordObject {
    std::uint32_t digit = 0;
};
void call_record(RecordObject const& object) noexcept { add_digit(object.digit); }
constinit RecordObject record_object{.digit = 3};
constexpr core::ErasedCall kRecord = core::ErasedCall::of<&call_record>(record_object);

// An object of a thread that writes its digit at its own end.
struct ThreadObject {
    bool is_used = false;
    ~ThreadObject() {
        if (is_used) add_digit(9);
    }
};

// Registers the two hooks and the record, and does the last acts itself after a refused record.
void end_with_a_record() noexcept {
    thread_local ThreadObject object{};
    object.is_used = true;
    bool const is_second_kept =
        os::run_at_thread_exit(os::ThreadExitPlace::second_probe, [] noexcept { add_digit(2); }).is_ok();
    bool const is_first_kept =
        os::run_at_thread_exit(os::ThreadExitPlace::first_probe, [] noexcept { add_digit(1); }).is_ok();
    core::Result<core::Unit, os::Errno> const record = os::run_last_at_thread_exit(kRecord);
    steps.has_registered = is_second_kept && is_first_kept && record.is_ok();
    steps.is_record_short_of_memory = record.err() == core::some(os::Errno::enomem);
    if (record.is_ok()) return;
    os::run_refused_hooks_now();
    kRecord();
}

// The endpoint that a foreign thread waits on, and the one that it holds at its end.
constinit w::endpoint_id waited_by_the_thread{};
constinit w::endpoint_id held_by_the_thread{};

// Waits, takes the second endpoint in the wait, and ends the wait before the thread ends.
void end_after_a_wait() noexcept {
    w::wait_scope const wait{waited_by_the_thread};
    static_cast<void>(w::note_holder(held_by_the_thread));
}

// The rounds of the destructors of the C library in which the key of the test used the base.
constinit core::Atomic<std::uint32_t> rounds_left{0};
constinit core::Atomic<std::uint32_t> rounds_run{0};

}  // namespace

CRUCIBLE_I_KNOW_WHAT_IM_DOING("ORACLE[thread-key-and-limit]: a thread, a thread key and a full table of mappings of the C library, as a foreign library makes them")
#include <pthread.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>

extern "C" {
int __real_pthread_setspecific(pthread_key_t key, void const* value) noexcept;
int __wrap_pthread_setspecific(pthread_key_t key, void const* value) noexcept;
// Error 12 is ENOMEM.
int __wrap_pthread_setspecific(pthread_key_t key, void const* value) noexcept {
    return is_refused() ? 12 : __real_pthread_setspecific(key, value);
}
}

namespace {

// The key of a round, before the key of the base and after it.
::pthread_key_t key_before{};
::pthread_key_t key_after{};
// The key whose destructor is a cancellation point, before the key of the base.
::pthread_key_t key_of_cancel{};

// Takes and gives a block, and asks for one more round of its key.  The value of a key is its own address.
void use_the_base_in_a_round(void* value) noexcept {
    static_cast<void>(rounds_run.fetch_add_acq_rel(1));
    if (!takes_a_block()) core::fatal("the host gives the block of a round");
    std::uint32_t const left = rounds_left.load_acquire() - 1;
    rounds_left.store_release(left);
    ::pthread_key_t const key = value == &key_before ? key_before : key_after;
    if (left > 0) static_cast<void>(__real_pthread_setspecific(key, value));
}

// The start step takes the keys of other libraries, and the key of a round that comes before the base.
[[gnu::constructor(::foundation::start_priority_of(::foundation::StartStep::fork_handlers))]] void
take_keys_before_the_base() noexcept {
    for (std::uint32_t taken = 0; taken < kKeysBefore; ++taken) {
        ::pthread_key_t key{};
        static_cast<void>(::pthread_key_create(&key, nullptr));
    }
    static_cast<void>(::pthread_key_create(&key_before, &use_the_base_in_a_round));
    static_cast<void>(::pthread_key_create(&key_of_cancel, [](void* /*value*/) noexcept { ::pthread_testcancel(); }));
}

// The three ends of a thread that skip the code after its body.  The first one returns from the body with a
// cancel that waits, and the destructor of a key then meets it.
void leave_a_cancel_behind() noexcept {
    static_cast<void>(__real_pthread_setspecific(key_of_cancel, &key_of_cancel));
    static_cast<void>(::pthread_cancel(::pthread_self()));
}
void call_the_exit_of_a_thread() noexcept { ::pthread_exit(nullptr); }
void meet_a_cancel() noexcept {
    static_cast<void>(::pthread_cancel(::pthread_self()));
    ::pthread_testcancel();
}

// Runs Check in a child of _Fork, which runs no fork hook and has only the calling thread.  Gives the answer of
// Check, and false for a child that a signal ends.
template <auto Check>
[[nodiscard]] bool holds_in_a_raw_child() noexcept {
    ::pid_t const child = ::_Fork();
    if (child == 0) ::_exit(Check() ? 0 : 1);
    int status = 1;
    return child > 0 && ::waitpid(child, &status, 0) == child && status == 0;
}

// The calling thread holds a heap, and the message is a block of a thread that the child lacks.
[[nodiscard]] bool drops_the_message() noexcept {
    release_the_message();
    static_cast<void>(alloc::flush_thread_outbox(alloc_of_test()));
    return alloc::alloc_root_.dropped_blocks() == 1 && alloc::alloc_root_.live_heaps() == 1;
}

// The calling thread holds no heap, so the repair of its release keeps none.  Later the thread gets a heap.
[[nodiscard]] bool releases_the_message_with_no_count() noexcept {
    release_the_message();
    bool const is_uncounted = alloc::alloc_root_.dropped_blocks() == 0 && alloc::alloc_root_.live_heaps() == 0;
    refuse_calls(0, 0);
    return is_uncounted && takes_a_block() && alloc::alloc_root_.live_heaps() == 1;
}

void take_the_key_after_the_base() noexcept {
    if (::pthread_key_create(&key_after, &use_the_base_in_a_round) != 0) core::fatal("the process has no free key");
}

// True when the key of the base, which lies between the two keys, has an index of 32 or more.
[[nodiscard]] bool is_base_key_high(TestRunnerCtx const& test) noexcept {
    bool const is_high = key_before >= kKeysInTheThread;
    CRUCIBLE_TEST_ASSERT(test, key_before < key_after && (is_high || key_after < kKeysInTheThread));
    return is_high;
}

// The steps of end_after_a_wait, but the thread ends inside its wait, and no destructor of the wait runs.
void end_inside_a_wait() noexcept {
    w::wait_scope const wait{waited_by_the_thread};
    static_cast<void>(w::note_holder(held_by_the_thread));
    ::pthread_exit(nullptr);
}

template <::pthread_key_t* Key>
void start_the_rounds() noexcept {
    static_cast<void>(__real_pthread_setspecific(*Key, Key));
}

// A thread of the C library that runs Body.
template <auto Body>
[[nodiscard]] ::pthread_t start_foreign_thread() noexcept {
    ::pthread_t thread{};
    auto* const enter = +[](void* /*argument*/) noexcept -> void* {
        Body();
        return nullptr;
    };
    if (::pthread_create(&thread, nullptr, enter, nullptr) != 0) core::fatal("the C library starts no thread");
    return thread;
}
void join_foreign_thread(::pthread_t thread) noexcept { static_cast<void>(::pthread_join(thread, nullptr)); }
template <auto Body>
void run_on_foreign_thread() noexcept {
    join_foreign_thread(start_foreign_thread<Body>());
}

// Makes mappings until the kernel refuses one more.  Each second page of a range with no access gets the access
// for reads, so it is a mapping of its own.  Complexity: linear in vm.max_map_count.
void fill_the_table_of_mappings() noexcept {
    constexpr std::size_t kPage = 4096;
    constexpr std::size_t kRange = std::size_t{1} << 34;
    void* const range = ::mmap(nullptr, kRange, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    if (range == MAP_FAILED) core::fatal("the kernel gives no range for the mappings of the test");
    auto* const first = static_cast<char*>(range);
    for (std::size_t at = kPage; at + kPage < kRange; at += 2 * kPage)
        if (::mprotect(first + at, kPage, PROT_READ) != 0) break;
    while (::mmap(nullptr, kPage, PROT_READ, MAP_SHARED | MAP_ANONYMOUS, -1, 0) != MAP_FAILED) {}
}

// Runs use_the_base_at_the_limit on a foreign thread that runs before set_limit.
template <class SetLimit>
void run_at_a_limit(SetLimit const& set_limit) noexcept {
    ::pthread_t const thread = start_foreign_thread<&use_the_base_at_the_limit>();
    wait_for(is_thread_ready);
    set_limit();
    is_limit_set.store_release(1);
    join_foreign_thread(thread);
}

}  // namespace
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

namespace {

// Runs body in a child of the test, which starts with no thread but its own one.
template <class Body>
void in_a_child(TestRunnerCtx const& test, Body const& body) {
    fp::Child child = fp::spawn_child(test, body).expect("the test starts a child");
    require_clean_exit(test, fp::wait(std::move(child)).expect("the test waits for its child"));
}

// The steps of a foreign thread at a limit.  With a low key, each step works, as with no limit.  With a high key,
// the take gives its error, the released block still comes home, and the thread keeps its slot.
template <class SetLimit>
void check_the_steps_at_a_limit(TestRunnerCtx const& test, SetLimit const& set_limit) noexcept {
    take_the_message();
    CRUCIBLE_TEST_ASSERT(test, taken_slots_of_caller() == 1);
    std::uint32_t const slots_before = ::foundation::live_thread_slots();
    run_at_a_limit(set_limit);
    CRUCIBLE_TEST_ASSERT(test, steps.has_taken == !kIsHighKey);
    CRUCIBLE_TEST_ASSERT(test, taken_slots_of_caller() == 0);
    CRUCIBLE_TEST_ASSERT(test, alloc::alloc_root_.live_heaps() == 1);
    CRUCIBLE_TEST_ASSERT(test, ::foundation::refused_slot_ends() == (kIsHighKey ? 1U : 0U));
    CRUCIBLE_TEST_ASSERT(test, ::foundation::live_thread_slots() == slots_before + (kIsHighKey ? 1U : 0U));
}

void a_foreign_thread_at_the_limits_ends_no_process(TestRunnerCtx const& test) {
    if constexpr (kHasSanitizer) {
        ::fixy::report(::fixy::Sink::Err, "[skipped] a sanitizer ends the process at a refused mapping\n");
        return;
    }
    in_a_child(test,
               [&test] noexcept { check_the_steps_at_a_limit(test, [] noexcept { fill_the_table_of_mappings(); }); });
    in_a_child(test, [&test](fp::ForkedChild const& forked) noexcept {
        check_the_steps_at_a_limit(test, [&test, &forked] noexcept {
            CRUCIBLE_TEST_ASSERT(test, fp::limit_address_space(test, forked, core::ByteCount{std::size_t{0}}).is_ok());
        });
    });
    pass(test, "  a_foreign_thread_at_the_limits_ends_no_process: PASSED\n");
}

// The memory of the joiner that the hooks of the thread write with plain stores.
struct JoinerMemory {
    std::uint32_t first_runs = 0;
    std::uint32_t second_runs = 0;
};
constinit JoinerMemory joiner_memory{};

// One thread of the thread door that registers two hooks and claims a slot and a heap.
void end_a_door_thread(TestRunnerCtx const& test, std::uint32_t passed, std::uint32_t refused) {
    std::uint32_t const slots_before = ::foundation::live_thread_slots();
    std::uint32_t const heaps_before = alloc::alloc_root_.live_heaps();
    joiner_memory = JoinerMemory{};
    refuse_calls(passed, refused);
    ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
    auto const values = ::fixy::thread::run_joined(bg, ::fixy::thread::ThreadOptions{}, [] noexcept {
                            static_cast<void>(os::run_at_thread_exit(os::ThreadExitPlace::first_probe, [] noexcept {
                                                  ++joiner_memory.first_runs;
                                              }).is_ok());
                            claim_a_slot();
                            static_cast<void>(os::run_at_thread_exit(os::ThreadExitPlace::second_probe, [] noexcept {
                                                  ++joiner_memory.second_runs;
                                              }).is_ok());
                            return takes_a_block();
                        }).expect("the host starts the thread of the test");
    CRUCIBLE_TEST_ASSERT(test, values.at(::fixy::index<0>()));
    CRUCIBLE_TEST_ASSERT(test, joiner_memory.first_runs == 1 && joiner_memory.second_runs == 1);
    CRUCIBLE_TEST_ASSERT(test, ::foundation::live_thread_slots() == slots_before);
    CRUCIBLE_TEST_ASSERT(test, alloc::alloc_root_.live_heaps() == heaps_before);
    refuse_calls(0, 0);
}

void a_door_thread_ends_whole_after_a_refusal(TestRunnerCtx const& test) {
    end_a_door_thread(test, 0, 0);
    end_a_door_thread(test, 0, kEachCall);
    // The refusals end in the middle, before each registration of the thread in turn, and before the last one.
    for (std::uint32_t refused = 1; refused <= 5; ++refused)
        end_a_door_thread(test, 0, refused);
    // The first registration succeeds, so no later one of the thread asks the C library.
    end_a_door_thread(test, 1, kEachCall);
    pass(test, "  a_door_thread_ends_whole_after_a_refusal: PASSED\n");
}

// What the body of a thread does at its end.
enum class BodyEnd : std::uint8_t {
    returns,
    ends_the_thread
};

// The first byte of the signal stack of the thread, which the thread writes before its end.
constinit core::Atomic<std::uint64_t> first_of_signal_stack{0};

void note_the_signal_stack() noexcept {
    TestRunnerCtx const test{::foundation::effects::testing::test()};
    first_of_signal_stack.store_release(os::read_alternate_stack(::fixy::signal::mint_test_signal_key(test))
                                            .expect("the kernel gives the signal stack of the thread")
                                            .first);
}

// True when a new map can take the place of the signal stack that the thread noted.  The kernel replaces no map
// there.  A sanitizer gives a thread a signal stack of its own, so the answer is then always true.
[[nodiscard]] bool is_signal_stack_free() noexcept {
    if constexpr (kHasSanitizer) return true;
    return os::map_guarded_region_at(os::RegionAddress{first_of_signal_stack.load_acquire()},
                                     core::ByteCount{os::kGuardBytes})
        .is_ok();
}

// One thread of the thread door that claims a slot and a heap and then runs End.  The slot and the heap go back after
// each end.  Only when the C library refused each hook, a body that ends the thread itself keeps the two.
template <auto End>
void end_a_door_thread_through(TestRunnerCtx const& test, BodyEnd body, std::uint32_t refused) {
    in_a_child(test, [&test, body, refused] noexcept {
        claim_a_slot();
        CRUCIBLE_TEST_ASSERT(test, takes_a_block());
        std::uint32_t const slots_before = ::foundation::live_thread_slots();
        std::uint32_t const heaps_before = alloc::alloc_root_.live_heaps();
        refuse_calls(0, refused);
        ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
        ::fixy::thread::run_joined(bg, ::fixy::thread::ThreadOptions{}, [] noexcept {
            claim_a_slot();
            steps.has_taken = takes_a_block();
            note_the_signal_stack();
            End();
        }).expect("the host starts the thread of the test");
        CRUCIBLE_TEST_ASSERT(test, steps.has_taken);
        CRUCIBLE_TEST_ASSERT(test, is_signal_stack_free());
        bool const has_no_hook = refused != 0 && body == BodyEnd::ends_the_thread;
        CRUCIBLE_TEST_ASSERT(test, ::foundation::live_thread_slots() == slots_before + (has_no_hook ? 1U : 0U));
        CRUCIBLE_TEST_ASSERT(test, alloc::alloc_root_.live_heaps() == heaps_before + (has_no_hook ? 1U : 0U));
    });
}

void end_a_door_thread_in_each_way(TestRunnerCtx const& test, std::uint32_t refused) {
    end_a_door_thread_through<&leave_a_cancel_behind>(test, BodyEnd::returns, refused);
    end_a_door_thread_through<&call_the_exit_of_a_thread>(test, BodyEnd::ends_the_thread, refused);
    end_a_door_thread_through<&meet_a_cancel>(test, BodyEnd::ends_the_thread, refused);
}

void a_join_returns_after_each_end_of_a_door_thread(TestRunnerCtx const& test) {
    end_a_door_thread_in_each_way(test, 0);
    end_a_door_thread_in_each_way(test, kEachCall);
    pass(test, "  a_join_returns_after_each_end_of_a_door_thread: PASSED\n");
}

// The bodies that ran in a case of a start.
constinit core::Atomic<std::uint32_t> bodies_run{0};
void count_a_body() noexcept { static_cast<void>(bodies_run.fetch_add_acq_rel(1)); }

// Starts two threads, whose stacks the C library then keeps, and calls set_limit.  A start of two threads then gives
// enomem, and it runs no body.
template <class SetLimit>
void refuse_a_start_at_a_limit(TestRunnerCtx const& test, SetLimit const& set_limit) noexcept {
    ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
    ::fixy::thread::ThreadOptions const options{};
    auto const start_two = [&bg, &options] noexcept {
        auto const body = [] noexcept { count_a_body(); };
        return ::fixy::thread::run_joined(bg, options, auto{body}, auto{body}).err();
    };
    CRUCIBLE_TEST_ASSERT(test, start_two().is_none());
    CRUCIBLE_TEST_ASSERT(test, bodies_run.load_acquire() == 2);
    set_limit();
    CRUCIBLE_TEST_ASSERT(test, start_two() == ::fixy::some(os::Errno::enomem));
    CRUCIBLE_TEST_ASSERT(test, bodies_run.load_acquire() == 2);
}

// A start of one thread beside the caller, and its error.
[[nodiscard]] ::fixy::Option<os::Errno> start_one_beside() noexcept {
    ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
    return ::fixy::thread::run_beside(
               bg, ::fixy::thread::ThreadOptions{}, [] noexcept { count_a_body(); }, [] noexcept { count_a_body(); })
        .err();
}

void a_start_at_the_limits_is_an_error(TestRunnerCtx const& test) {
    if constexpr (kIsUnderEmulator) {
        ::fixy::report(::fixy::Sink::Err, "[skipped] the emulator ignores a limit of the address space\n");
        return;
    }
    if constexpr (kHasTraces) {
        ::fixy::report(::fixy::Sink::Err, "[skipped] the trace of a thread cannot grow at the limit\n");
        return;
    }
    // The door takes the memory of the signal stack before it asks the C library, so AddressSanitizer sees no refusal.
    in_a_child(test, [&test](fp::ForkedChild const& forked) noexcept {
        refuse_a_start_at_a_limit(test, [&test, &forked] noexcept {
            CRUCIBLE_TEST_ASSERT(test, fp::limit_address_space(test, forked, core::ByteCount{std::size_t{0}}).is_ok());
        });
        CRUCIBLE_TEST_ASSERT(test, start_one_beside() == ::fixy::some(os::Errno::enomem));
        CRUCIBLE_TEST_ASSERT(test, bodies_run.load_acquire() == 2);
    });
    if constexpr (!kHasSanitizer) {
        in_a_child(test, [&test] noexcept {
            refuse_a_start_at_a_limit(test, [] noexcept { fill_the_table_of_mappings(); });
            CRUCIBLE_TEST_ASSERT(test, start_one_beside() == ::fixy::some(os::Errno::enomem));
        });
        // One signal stack takes two times the bytes of a guard.
        in_a_child(test, [&test](fp::ForkedChild const& forked) noexcept {
            refuse_a_start_at_a_limit(test, [&test, &forked] noexcept {
                CRUCIBLE_TEST_ASSERT(
                    test, fp::limit_address_space(test, forked, core::ByteCount{3 * os::kGuardBytes}).is_ok());
            });
            CRUCIBLE_TEST_ASSERT(test, start_one_beside().is_none());
            CRUCIBLE_TEST_ASSERT(test, bodies_run.load_acquire() == 4);
        });
    }
    pass(test, "  a_start_at_the_limits_is_an_error: PASSED\n");
}

// Runs Body on a foreign thread that gets no heap, with a block of the main thread as the message.
template <auto Body>
void run_with_no_heap() noexcept {
    take_the_message();
    refuse_calls(0, kEachCall);
    run_on_foreign_thread<Body>();
    refuse_calls(0, 0);
}

void a_thread_with_no_heap_releases_through_each_door(TestRunnerCtx const& test) {
    in_a_child(test, [&test] noexcept {
        run_with_no_heap<&release_the_message>();
        CRUCIBLE_TEST_ASSERT(test, taken_slots_of_caller() == 0);
        run_with_no_heap<&release_the_message_as_an_own_block>();
        CRUCIBLE_TEST_ASSERT(test, taken_slots_of_caller() == 0 && alloc::alloc_root_.live_heaps() == 1);
    });
    expect_dies(
        test,
        [] noexcept {
            run_with_no_heap<[] noexcept {
                message = kAddressOfNoWindow;
                release_the_message();
            }>();
        },
        "outside the window of the heap");
    pass(test, "  a_thread_with_no_heap_releases_through_each_door: PASSED\n");
}

// A limit of the address space refuses the start of the allocator in a child whose parent took no block.
void a_release_with_no_allocator_ends_the_process(TestRunnerCtx const& test) {
    if constexpr (kHasSanitizer || kIsUnderEmulator) {
        ::fixy::report(::fixy::Sink::Err, "[skipped] the host of the test gives no limit of the address space\n");
        return;
    }
    CRUCIBLE_TEST_ASSERT(test, !alloc::alloc_root_.is_ready());
    fp::Child child =
        fp::spawn_child(test, [&test](fp::ForkedChild const& forked) noexcept {
            CRUCIBLE_TEST_ASSERT(test, fp::limit_address_space(test, forked, core::ByteCount{std::size_t{0}}).is_ok());
            message = kAddressOfNoWindow;
            release_the_message();
        }).expect("the test starts a child");
    require_death(test, fp::wait(std::move(child)).expect("the test waits for its child"),
                  "outside the window of the heap");
    pass(test, "  a_release_with_no_allocator_ends_the_process: PASSED\n");
}

// The calling thread forked with a heap that holds the message.  A new thread with no heap makes the first slow path of
// the child, so its repair seals that heap.  The first tick of the calling thread ends the seal, and its heap has the
// message back.
[[nodiscard]] bool gets_the_message_back() noexcept {
    refuse_calls(0, kEachCall);
    run_on_foreign_thread<&release_the_message>();
    refuse_calls(0, 0);
    if (alloc::alloc_root_.live_heaps() != 0 || alloc::alloc_root_.dropped_blocks() != 0) return false;
    // Each refill of the bin is one slow path, and the takes go on until the tick counts this heap as held.
    constexpr std::size_t kMostTakes = std::size_t{1} << 20;
    std::size_t taken = 0;
    for (; taken < kMostTakes && alloc::alloc_root_.live_heaps() == 0; ++taken)
        static_cast<void>(::foundation::heap::RawHeap::allocate(::foundation::effects::testing::test(),
                                                                alloc::current_heap(), kClassOfMessage));
    return alloc::alloc_root_.live_heaps() == 1 && taken_slots_of_caller() == taken;
}

// The answer of a raw child of a foreign thread.
constinit bool is_child_right = false;

void a_raw_child_releases_a_block_of_a_sealed_heap(TestRunnerCtx const& test) {
    if constexpr (kHasSanitizer) {
        ::fixy::report(::fixy::Sink::Err, "[skipped] a sanitizer does not follow a child of _Fork\n");
        return;
    }
    in_a_child(test, [&test] noexcept {
        take_the_message();
        run_on_foreign_thread<[] noexcept {
            static_cast<void>(alloc::thread_heap(alloc_of_test()));
            is_child_right = holds_in_a_raw_child<&drops_the_message>();
        }>();
        CRUCIBLE_TEST_ASSERT(test, is_child_right);
    });
    in_a_child(test, [&test] noexcept {
        run_with_no_heap<[] noexcept {
            is_child_right = holds_in_a_raw_child<&releases_the_message_with_no_count>();
        }>();
        CRUCIBLE_TEST_ASSERT(test, is_child_right);
    });
    in_a_child(test, [&test] noexcept {
        take_the_message();
        CRUCIBLE_TEST_ASSERT(test, taken_slots_of_caller() == 1);
        CRUCIBLE_TEST_ASSERT(test, holds_in_a_raw_child<&gets_the_message_back>());
    });
    pass(test, "  a_raw_child_releases_a_block_of_a_sealed_heap: PASSED\n");
}

// A foreign thread with three registrations, of which the C library refuses the first calls.  When it keeps the
// record in the end, it runs the hooks and the record after the object of the thread.  Else the thread runs them
// itself, before the object.
void end_a_thread_with_a_record(TestRunnerCtx const& test, std::uint32_t refused) {
    constexpr std::uint32_t kRegistrations = 3;
    bool const is_record_kept = refused < kRegistrations;
    order.store_release(0);
    refuse_calls(0, refused);
    run_on_foreign_thread<&end_with_a_record>();
    refuse_calls(0, 0);
    CRUCIBLE_TEST_ASSERT(test, order.load_acquire() == (is_record_kept ? 9123U : 1239U));
    CRUCIBLE_TEST_ASSERT(test, steps.has_registered == (refused == 0));
    CRUCIBLE_TEST_ASSERT(test, steps.is_record_short_of_memory == !is_record_kept);
}

void the_record_is_last_after_a_refusal(TestRunnerCtx const& test) {
    for (std::uint32_t refused = 0; refused <= 3; ++refused)
        end_a_thread_with_a_record(test, refused);
    end_a_thread_with_a_record(test, kEachCall);
    pass(test, "  the_record_is_last_after_a_refusal: PASSED\n");
}

void a_refused_slot_stays_held_and_counts(TestRunnerCtx const& test) {
    in_a_child(test, [&test] noexcept {
        claim_a_slot();
        CRUCIBLE_TEST_ASSERT(test, ::foundation::live_thread_slots() == 1 && ::foundation::refused_slot_ends() == 0);
        // The claim of the heap registers again and succeeds, so the hook of the slot runs too.
        refuse_calls(0, 1);
        run_on_foreign_thread<&claim_a_slot_and_then_a_heap>();
        CRUCIBLE_TEST_ASSERT(test, steps.has_taken && ::foundation::refused_slot_ends() == 1);
        CRUCIBLE_TEST_ASSERT(test, ::foundation::live_thread_slots() == 1);
        // With no later registration, the slot stays held.
        refuse_calls(0, 1);
        run_on_foreign_thread<&claim_a_slot>();
        CRUCIBLE_TEST_ASSERT(test, ::foundation::refused_slot_ends() == 2);
        CRUCIBLE_TEST_ASSERT(test, ::foundation::live_thread_slots() == 2);
        // A child has only the slot of its one thread.
        in_a_child(test, [&test] noexcept {
            CRUCIBLE_TEST_ASSERT(test, ::foundation::refused_slot_ends() == 0);
            CRUCIBLE_TEST_ASSERT(test, ::foundation::live_thread_slots() == 1);
        });
    });
    pass(test, "  a_refused_slot_stays_held_and_counts: PASSED\n");
}

// The Resources of the two channels, whose priorities let the test thread wait on the first one while it holds an
// end of the second one.
struct HighEnd {
    static constexpr s::SessionReach session_reach = s::SessionReach::Local;
    static constexpr w::priority session_priority{1};
    [[no_unique_address]] s::MoveOnlyResource one_holder{};
};
struct LowEnd {
    static constexpr s::SessionReach session_reach = s::SessionReach::Local;
    [[no_unique_address]] s::MoveOnlyResource one_holder{};
};
using Idle = s::Recv<int, s::End>;

// The trace points of a wait after which the watch reported each cycle that it holds: the first trace of the wait, the
// second one that confirms it, and one more.
constexpr std::uint64_t kTracePointsToAReport = w::suspect_after_trace_points + 2 * w::confirm_after_trace_points;

// A wait of the calling thread whose peer an ended thread holds.  A foreign thread runs Body with refused hooks: it
// waits on an end of a second channel, whose peer the calling thread holds, and takes the peer of the wait.  Its
// slot stays held, so the watch reads it as a live thread.
template <auto Body>
void wait_for_an_ended_thread(TestRunnerCtx const& test) noexcept {
    TestRunnerCtx const ctx{::foundation::effects::testing::test()};
    auto waited = s::mint_session<Idle>(ctx, HighEnd{});
    auto waited_peer = s::mint_session<Idle>(ctx, HighEnd{});
    auto thread_waits = s::mint_session<Idle>(ctx, LowEnd{});
    auto held = s::mint_session<Idle>(ctx, LowEnd{});
    w::link(waited.watch_endpoint(), waited_peer.watch_endpoint());
    w::link(thread_waits.watch_endpoint(), held.watch_endpoint());
    held_by_the_thread = waited_peer.watch_endpoint();
    waited_by_the_thread = thread_waits.watch_endpoint();
    std::uint32_t const slots_before = ::foundation::live_thread_slots();
    refuse_calls(0, kEachCall);
    run_on_foreign_thread<Body>();
    refuse_calls(0, 0);
    CRUCIBLE_TEST_ASSERT(test, ::foundation::live_thread_slots() == slots_before + 1);
    {
        w::wait_scope wait{waited.watch_endpoint()};
        while (wait.trace_points() < kTracePointsToAReport)
            wait.poll();
    }
    std::move(waited).detach(s::detach_reason::TestInstrumentation{});
    std::move(waited_peer).detach(s::detach_reason::TestInstrumentation{});
    std::move(thread_waits).detach(s::detach_reason::TestInstrumentation{});
    std::move(held).detach(s::detach_reason::TestInstrumentation{});
}

void the_watch_follows_an_ended_thread_only_inside_a_wait(TestRunnerCtx const& test) {
    in_a_child(test, [&test] noexcept { wait_for_an_ended_thread<&end_after_a_wait>(test); });
    expect_dies(
        test, [&test] noexcept { wait_for_an_ended_thread<&end_inside_a_wait>(test); }, "DEADLOCK ACROSS SESSIONS");
    pass(test, "  the_watch_follows_an_ended_thread_only_inside_a_wait: PASSED\n");
}

// Runs the rounds of the key of Start on a foreign thread, and gives the heaps that stay held.
template <auto Start>
[[nodiscard]] std::uint32_t heaps_held_after_rounds(TestRunnerCtx const& test, std::uint32_t rounds) {
    std::uint32_t const before = alloc::alloc_root_.live_heaps();
    rounds_run.store_release(0);
    rounds_left.store_release(rounds);
    run_on_foreign_thread<Start>();
    CRUCIBLE_TEST_ASSERT(test, rounds_run.load_acquire() == rounds);
    return alloc::alloc_root_.live_heaps() - before;
}

void a_key_that_uses_the_base_in_each_round_rests(TestRunnerCtx const& test) {
    CRUCIBLE_TEST_ASSERT(test, takes_a_block());
    for (std::uint32_t rounds = 1; rounds <= kRoundsOfTest; ++rounds) {
        CRUCIBLE_TEST_ASSERT(test, heaps_held_after_rounds<&start_the_rounds<&key_before>>(test, rounds) == 0);
        // After the hook of the last round, no round is left for the heap.
        bool const is_last = rounds == os::kThreadExitRounds;
        std::uint32_t const held = heaps_held_after_rounds<&start_the_rounds<&key_after>>(test, rounds);
        CRUCIBLE_TEST_ASSERT(test, held == (is_last ? 1U : 0U));
    }
    pass(test, "  a_key_that_uses_the_base_in_each_round_rests: PASSED\n");
}

}  // namespace

int main() {
    TestRunnerCtx const test{::foundation::effects::testing::test()};
    take_the_key_after_the_base();
    CRUCIBLE_TEST_ASSERT(test, is_base_key_high(test) == kIsHighKey);
    // This case comes before the first take of the process.
    a_release_with_no_allocator_ends_the_process(test);
    a_foreign_thread_at_the_limits_ends_no_process(test);
    a_door_thread_ends_whole_after_a_refusal(test);
    a_join_returns_after_each_end_of_a_door_thread(test);
    a_start_at_the_limits_is_an_error(test);
    a_thread_with_no_heap_releases_through_each_door(test);
    a_raw_child_releases_a_block_of_a_sealed_heap(test);
    the_record_is_last_after_a_refusal(test);
    a_refused_slot_stays_held_and_counts(test);
    the_watch_follows_an_ended_thread_only_inside_a_wait(test);
    a_key_that_uses_the_base_in_each_round_rests(test);
    pass(test, "test_thread_exit_refusals: PASSED\n");
    return 0;
}
