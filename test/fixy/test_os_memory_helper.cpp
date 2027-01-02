// The memory helper of the process (fixy/os/MemoryHelper.h).  Each case runs in a child of its own,
// because a process has one helper.
//
//   - A take past the limit starts the helper, a take below it starts none, and the helper ends when
//     the free memory went back.  The next takes past the limit start it again.
//   - A take of a chunk starts it too, and it returns the chunks of a heap.  It takes no thread slot.
//   - Takes that pass the limit at the end of a helper: their memory goes back with no later take.
//   - With the setting off, no take starts it, and a change to off ends one that runs, also in a sleep of an
//     hour.  A change to on starts it at once when the allocator holds more than the limit.
//   - The setting off and the end of the process come while the helper registers the barrier of the process, which no
//     signal ends early.  Both wait for that sleep and end well.
//   - A start that the host refuses comes again after 10 MiB more, and each take still gets its span.  A
//     refusal after the end of a helper leaves that helper to the join of off.
//   - A thread with the policy SCHED_IDLE or SCHED_BATCH gives the helper its own.
//   - A thread with one CPU starts a helper with each other CPU that the process had at its start.  In a child of a
//     fork, the helper has the CPUs that the child had at the fork, also when that is one.
//   - The helper has the shortest slice of the scheduler in a turn, on a kernel that gives a thread one of its own.  It
//     sleeps with the slice of each other thread, because an answer to a hit begins with that one.
//   - A start adds the small stack of the helper to the address space of the process, and no large map beside it.
//   - A purger of the program gets the claim while the helper sleeps.  The helper stays, and no take starts a
//     second one.  After the end of that purger, the free memory goes back with no take of the program.
//   - Threads that take, and threads that change the setting, at one time.  Then each take past an armed limit
//     has its answer, and after a last change to on, the free memory goes back.
//   - The helper blocks each signal but the ones of a fault, also the abort.  It opens the ones of a fault when
//     its starter blocks them.  The starter has its own mask after a start and after a refused start.
//
// No case sees these parts, because each one needs a clock or a right: the sleep of two decay times after two idle
// turns, the stop in the middle of a generation, SCHED_OTHER for the helper of a real-time thread, and the time of a
// take while the last helper is in the tail of its thread.  test_return_budget.cpp tests what a turn returns with
// MemoryHelper::automatic, and test_memory_helper_cores.cpp tests when such a helper starts.
//
// A wait of a case ends when the helper did its work, and it has a bound so that a stop of the helper
// fails the case.  The parent ends a child that runs longer than kLongestCase, and the case then fails.  The
// child writes its round and the state of the helper some time before that, so its output tells a slow child from
// a lost take.  After a lost take, the bytes stay past the limit and no helper runs.

#include <fixy/os/MemoryHelper.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/ChunkPurger.h>
#include <fixy/os/GrantKey.h>
#include <fixy/os/OwnedThread.h>
#include <fixy/os/Process.h>
#include <fixy/os/Sched.h>
#include <fixy/os/SignalTesting.h>
#include <fixy/os/ThreadTasks.h>
#include <fixy/os/Time.h>
#include <foundation/ThreadSlot.h>
#include <foundation/algebra/lattices/AffinityLattice.h>
#include <foundation/alloc/HeapState.h>
#include <foundation/alloc/HeldMemory.h>
#include <foundation/alloc/Root.h>
#include <foundation/alloc/Spans.h>
#include <foundation/core/List.h>
#include <foundation/core/MemoryRuns.h>
#include <foundation/core/Report.h>
#include <foundation/core/Text.h>
#include <foundation/effects/Effect.h>
#include <foundation/heap/RawHeap.h>
#include <foundation/os/Directory.h>
#include <foundation/os/File.h>
#include <foundation/os/PageSource.h>
#include <foundation/os/PathText.h>
#include <foundation/os/ProcessBarrier.h>
#include <foundation/os/SchedWords.h>
#include <foundation/os/SignalDoor.h>
#include <foundation/os/SignalWords.h>

#include "thread_limit.h"

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

namespace alloc = ::foundation::alloc;
namespace core = ::foundation::core;
namespace eff = ::foundation::effects;
namespace fp = ::fixy::process;
namespace heap = ::foundation::heap;
namespace os = ::foundation::os;
namespace pages = ::fixy::pages;
using ::foundation::algebra::lattices::AffinityMask;
using pages::has_memory_helper;
using pages::MemoryHelper;

constexpr ::fixy::TestRunnerCtx kTest{eff::testing::test()};
[[nodiscard]] constexpr ::fixy::BgLoadCtx grant_setter() noexcept { return ::fixy::BgLoadCtx{eff::testing::bg()}; }

constexpr std::uint64_t kMillisecond = 1000000;
constexpr std::size_t kSpanBytes = std::size_t{4} << 20;
constexpr std::uint8_t kStamp = 0x5a;
constexpr std::uint32_t kMostWaits = 30000;
constexpr fp::WaitLimit kLongestCase{60000};
// The time from the first wait of a child to the line that tells its state.
constexpr std::uint64_t kNearLongestCase = 45000 * kMillisecond;
// The looks of a wait before it sleeps.  A wait for the helper needs some thousand looks on a host with a free CPU.
constexpr std::uint32_t kMostLooks = 20000;

// The spans of a case.  The third one makes the held bytes pass kHelperStartBytes.
constexpr std::size_t kSpansPastTheLimit = 3;
constexpr std::size_t kMostSpans = 16;
using Spans = core::FixedList<alloc::NodeSpan, kMostSpans>;
static_assert(kSpansPastTheLimit * kSpanBytes > pages::kHelperStartBytes.raw()
              && (kSpansPastTheLimit - 1) * kSpanBytes < pages::kHelperStartBytes.raw());

// One take of a wide span passes each limit, because it is larger than the step from one limit to the next.
constexpr std::size_t kWideSpanBytes = std::size_t{16} << 20;
static_assert(kWideSpanBytes > pages::kHelperStartBytes.raw());

[[nodiscard]] alloc::NodeSpan take_unread_span(std::size_t bytes = kSpanBytes) noexcept {
    alloc::SpanRequest const request{::fixy::ByteCount{bytes}, os::Placement{}};
    return alloc::mint_node_span(eff::testing::test().alloc, request).expect("the host maps a span of the test");
}

void take_spans(Spans& spans, std::size_t count) noexcept {
    for (std::size_t taken = 0; taken < count; ++taken) {
        alloc::NodeSpan span = take_unread_span();
        core::fill(span.view(), kStamp);
        static_cast<void>(spans.append(std::move(span)).expect("the list has room for the spans of a case"));
    }
}

// Takes some spans, reads their last bytes, and gives them back.
void take_and_give(std::size_t count) noexcept {
    Spans spans{};
    take_spans(spans, count);
    for (alloc::NodeSpan const& span : spans)
        CRUCIBLE_TEST_ASSERT(kTest, *span.view().get(kSpanBytes - 1).expect("the last byte") == kStamp);
}

// Takes three spans and gives them back with no write to their pages, so the takes come close together.
void pass_the_limit() noexcept {
    Spans spans{};
    for (std::size_t taken = 0; taken < kSpansPastTheLimit; ++taken)
        static_cast<void>(spans.append(take_unread_span()).expect("the list has room for three spans"));
}

[[nodiscard]] std::uint64_t count_starts() noexcept { return pages::memory_helper_counts().starts; }
[[nodiscard]] std::uint64_t count_refused_starts() noexcept { return pages::memory_helper_counts().refused_starts; }

[[nodiscard]] bool is_memory_back() noexcept { return alloc::process_held_memory.held() < pages::kHelperEndBytes; }

// The round of a case that has rounds.
core::Atomic<std::uint32_t> present_round{0};

void report_state(core::TextView when) noexcept {
    core::report(core::Sink::Err, "{}, in round {}: {} helper runs, {} KiB held, {}, {} starts, {} refused starts\n",
                 when, present_round.load_acquire(), has_memory_helper() ? core::TextView{"a"} : core::TextView{"no"},
                 alloc::process_held_memory.held().raw() >> 10,
                 alloc::process_held_memory.is_past_limit() ? core::TextView{"past the limit"}
                                                            : core::TextView{"below the limit"},
                 count_starts(), count_refused_starts());
}

// Writes the state one time when the child comes near kLongestCase.  The clock decides nothing else.
void tell_near_the_end() noexcept {
    static core::Atomic<std::uint32_t> has_told{0};
    static os::MonotonicStamp const first_wait = os::monotonic_nanoseconds();
    std::uint64_t const passed = os::nanoseconds_since(os::monotonic_nanoseconds(), first_wait)
                                     .value_or(os::Nanoseconds{std::uint64_t{0}})
                                     .raw();
    bool const is_near = passed > kNearLongestCase;
    if (is_near && has_told.exchange_acq_rel(1) == 0) report_state("the child is near its limit");
}

template <class Condition>
void wait_until(Condition const& condition) noexcept {
    auto const sleeper = ::fixy::time::mint_bounded_sleep<kMillisecond>(grant_setter());
    for (std::uint32_t waits = 0; !condition(); ++waits) {
        if (waits == kMostWaits) report_state("the wait is over");
        CRUCIBLE_TEST_ASSERT(kTest, waits < kMostWaits && "the helper did not do its work");
        tell_near_the_end();
        static_cast<void>(sleeper.sleep_for(kMillisecond));
    }
}

void spin_for(std::uint32_t pauses) noexcept {
    for (std::uint32_t passed = 0; passed < pauses; ++passed)
        CRUCIBLE_SPIN_PAUSE;
}

// Waits with no sleep, and gives the count of the pauses.  After kMostLooks the wait sleeps between its looks, so it
// gives its CPU to the helper on a busy host, and the count is none.
template <class Condition>
[[nodiscard]] core::Option<std::uint32_t> spin_until(Condition const& condition) noexcept {
    for (std::uint32_t pauses = 0; pauses < kMostLooks; ++pauses) {
        if (condition()) return core::some(pauses);
        CRUCIBLE_SPIN_PAUSE;
    }
    wait_until(condition);
    return core::none;
}

void set_helper(MemoryHelper setting, std::uint64_t decay) noexcept {
    pages::set_memory_helper_decay(kTest, os::Nanoseconds{decay});
    pages::set_memory_helper(grant_setter(), setting);
}

void require_clean_end(fp::Child child) noexcept {
    fp::ChildReport const report =
        fp::wait_within(std::move(child), kLongestCase).expect("the test waits for its child");
    bool const is_clean = report.is_exit_with(0);
    if (!is_clean) core::report(core::Sink::Err, "the child wrote:\n{}\n", report.output());
    CRUCIBLE_TEST_ASSERT(kTest, is_clean);
}

template <class Body>
void require_clean_child(Body body) noexcept {
    require_clean_end(fp::spawn_child(kTest, std::move(body)).expect("the test starts a child"));
}

using ProcText = core::FixedText<4096>;

// The text of a file of one thread.  A thread that ended before the read gives an empty text.
void read_proc(os::AbsoluteCText path, ProcText& text) noexcept {
    static_cast<void>(os::read_file(eff::testing::test().io, eff::testing::test().block, path, text));
}

// The name of a file in the directory of a thread.
using ThreadFile = core::TextLiteral<8>;
constexpr ThreadFile kStatus{"/status"};
constexpr ThreadFile kStat{"/stat"};
constexpr ThreadFile kSched{"/sched"};

// The text of a file of the thread of the helper, or an empty text while no thread has its name.
void read_proc_of_helper(ThreadFile const& file, ProcText& found) noexcept {
    found = ProcText{};
    os::for_each_entry(eff::testing::test().io, eff::testing::test().block, eff::testing::test().nondet,
                       "/proc/self/task",
                       [&found, &file](os::DirectoryEntry const& entry) noexcept {
                           auto const read_file_of_task = [&entry](ThreadFile const& of_task) noexcept {
                               auto const path = os::join_absolute_path<320>(core::TextLiteral{"proc/self/task/"},
                                                                             entry.name(), of_task);
                               ProcText text{};
                               read_proc(path.c_text(), text);
                               return text;
                           };
                           ProcText const status = read_file_of_task(kStatus);
                           if (!core::starts_with(status.view(), "Name:\tcrucible-memory\n")) return os::Visit::proceed;
                           found = read_file_of_task(file);
                           return os::Visit::stop;
                       })
        .expect("the kernel lists the threads of the process");
}

// Waits until the kernel ended the thread of the last helper, which had its name long before.
void wait_for_exit_of_helper() noexcept {
    wait_until([] noexcept {
        ProcText status{};
        read_proc_of_helper(kStatus, status);
        return !has_memory_helper() && status.size() == 0;
    });
}

void helper_starts_past_the_limit() noexcept {
    set_helper(MemoryHelper::on, kMillisecond);
    {
        Spans spans{};
        take_spans(spans, kSpansPastTheLimit - 1);
        CRUCIBLE_TEST_ASSERT(kTest, count_starts() == 0 && !has_memory_helper());
        take_spans(spans, 1);
        CRUCIBLE_TEST_ASSERT(kTest, count_starts() == 1);
    }
    // A helper before its last look can go on, and then the next takes start none.
    wait_for_exit_of_helper();
    CRUCIBLE_TEST_ASSERT(kTest, is_memory_back());
    Spans spans{};
    take_spans(spans, kSpansPastTheLimit);
    CRUCIBLE_TEST_ASSERT(kTest, count_starts() == 2);
}

// The host refuses the helper after the end of the first one.  The process still joins that one, when it turns
// the helper off.
void refused_start_after_an_end() noexcept {
    set_helper(MemoryHelper::on, kMillisecond);
    pass_the_limit();
    wait_for_exit_of_helper();
    CRUCIBLE_TEST_ASSERT(kTest, count_starts() == 1);
    CRUCIBLE_TEST_ASSERT(kTest, ::test_thread_limit::limit_threads_to_one());
    Spans spans{};
    take_spans(spans, 2 * kSpansPastTheLimit);
    CRUCIBLE_TEST_ASSERT(kTest, count_starts() == 1 && count_refused_starts() == 2 && !has_memory_helper());
}

// Takes blocks until a take of a chunk starts the helper, and gives them back.
void start_with_blocks() noexcept {
    constexpr alloc::SizeClass kClass = alloc::SizeClass::constant<48>();
    core::FixedList<alloc::AddressWord, 2048> blocks{};
    alloc::HeapState& own = alloc::thread_heap(eff::testing::test().alloc);
    while (count_starts() == 0)
        static_cast<void>(blocks.append(heap::RawHeap::allocate(eff::testing::test(), own, kClass))
                              .expect("the list has room for the blocks past the limit"));
    CRUCIBLE_TEST_ASSERT(kTest, alloc::process_held_memory.held() > pages::kHelperStartBytes);
    for (alloc::AddressWord const block : blocks)
        heap::RawHeap::release(eff::testing::test(), own, kClass, block);
}

// The end of the thread gives the chunks of its heap back.  No take and no step of the case claims a thread
// slot.  A slot of the helper would register a hook of its end, which takes the lock of the loader.
void helper_returns_chunks_and_takes_no_slot() noexcept {
    std::uint32_t const slots = ::foundation::thread_slot_high_water();
    set_helper(MemoryHelper::on, kMillisecond);
    ::fixy::thread::run_joined_raw_probe(grant_setter(), kTest,
                                         "the thread starts the helper of the process on purpose",
                                         ::fixy::thread::ThreadOptions{}, [] noexcept { start_with_blocks(); })
        .expect("the host starts the thread of the case");
    wait_until([] noexcept { return !has_memory_helper(); });
    CRUCIBLE_TEST_ASSERT(kTest, is_memory_back());
    CRUCIBLE_TEST_ASSERT(kTest, ::foundation::thread_slot_high_water() == slots);
}

// The count falls below the end of the helper in the last step.  The helper then looks at the count, lets the
// takes start the next helper, and ends.  A take between that look and the end starts nothing, so the helper looks
// one more time after its end.  Each even round counts the pauses from the fall to the end.  The next round takes
// at about that time, a little earlier each time, so the rounds meet each part of the end.  No take comes after
// that one, so only a helper gives its memory back.
void no_take_is_lost_at_the_end() noexcept {
    constexpr std::uint32_t kMostLead = 128;
    constexpr std::uint32_t kRounds = 2 * kMostLead;
    set_helper(MemoryHelper::on, kMillisecond / 20);
    std::uint32_t pauses_to_end = 0;
    for (std::uint32_t round = 0; round < kRounds; ++round) {
        present_round.store_release(round);
        static_cast<void>(take_unread_span(kWideSpanBytes));
        static_cast<void>(spin_until([] noexcept { return is_memory_back(); }));
        if (round % 2 == 0) {
            pauses_to_end = spin_until([] noexcept { return !has_memory_helper(); }).value_or(pauses_to_end);
            continue;
        }
        spin_for(::fixy::saturating_sub(pauses_to_end, round / 2 % kMostLead));
        static_cast<void>(take_unread_span(kWideSpanBytes));
        static_cast<void>(spin_until([] noexcept { return is_memory_back(); }));
    }
}

void setting_off_starts_none() noexcept {
    set_helper(MemoryHelper::off, kMillisecond);
    take_and_give(2 * kSpansPastTheLimit);
    CRUCIBLE_TEST_ASSERT(kTest, count_starts() == 0 && !has_memory_helper());
    // The spans are free, and the program at rest takes no more.
    pages::set_memory_helper(grant_setter(), MemoryHelper::on);
    CRUCIBLE_TEST_ASSERT(kTest, count_starts() == 1);
    pages::set_memory_helper(grant_setter(), MemoryHelper::off);
    CRUCIBLE_TEST_ASSERT(kTest, !has_memory_helper());
}

// The helper sleeps for an hour, and only the wake of the setting ends that sleep.
void setting_off_wakes_the_helper() noexcept {
    set_helper(MemoryHelper::on, 3600000 * kMillisecond);
    pass_the_limit();
    CRUCIBLE_TEST_ASSERT(kTest, count_starts() == 1);
    wait_until([] noexcept {
        ProcText status{};
        read_proc_of_helper(kStatus, status);
        return ::fixy::find(status.view(), core::TextView{"\nState:\tS"}).is_some();
    });
    pages::set_memory_helper(grant_setter(), MemoryHelper::off);
    CRUCIBLE_TEST_ASSERT(kTest, !has_memory_helper());
}

using MaskText = core::FixedText<16>;

// The mask of the blocked signals in the status of a thread: 16 digits.
[[nodiscard]] MaskText blocked_signals_of(core::TextView status) noexcept {
    constexpr core::TextView kKey{"\nSigBlk:\t"};
    std::size_t const at = ::fixy::find(status, kKey).expect("a status has the mask of the blocked signals");
    MaskText mask{};
    mask.append(status.suffix_after(at + kKey.size()).prefix_up_to(MaskText::capacity)).expect("a mask has 16 digits");
    return mask;
}

[[nodiscard]] MaskText own_blocked_signals() noexcept {
    ProcText own{};
    read_proc(os::AbsoluteCText{"/proc/thread-self/status"}, own);
    return blocked_signals_of(own.view());
}

[[nodiscard]] bool has_own_blocked_signals(MaskText const& expected) noexcept {
    MaskText const own = own_blocked_signals();
    return own.view() == expected.view();
}

// Waits for the name of the one helper that started, and gives the text of a file of its thread.
void wait_for_proc_of_helper(ThreadFile const& file, ProcText& found) noexcept {
    CRUCIBLE_TEST_ASSERT(kTest, count_starts() == 1 && count_refused_starts() == 0);
    // The thread opens the signals of a fault before it takes its name.
    wait_until([&found, &file] noexcept {
        read_proc_of_helper(file, found);
        return found.size() != 0;
    });
}

// Starts the helper with some spans that stay, and gives the text of a file of its thread.
void read_proc_of_started_helper(ThreadFile const& file, Spans& held, ProcText& found) noexcept {
    set_helper(MemoryHelper::on, 50 * kMillisecond);
    take_spans(held, kSpansPastTheLimit);
    wait_for_proc_of_helper(file, found);
}

// Returns while the helper registers the barrier of the process, a sleep of the kernel that no signal ends, or after many
// looks.  The helper registers it after its first period, when the base did not do it before its first thread.  That thread
// starts with the setting off here, so the base does not.
void meet_the_registration_of_the_barrier(Spans& held) noexcept {
    pages::set_memory_helper(grant_setter(), MemoryHelper::off);
    ::fixy::thread::mint_owned_thread(grant_setter(), ::fixy::thread::ThreadOptions{}, [] noexcept {})
        .expect("the host starts a thread")
        .join();
    CRUCIBLE_TEST_ASSERT(kTest, !os::has_process_barrier());
    set_helper(MemoryHelper::on, kMillisecond / 10);
    take_spans(held, kSpansPastTheLimit);
    bool has_met = false;
    for (std::uint32_t looks = 0; looks < 2000 && !has_met; ++looks) {
        ProcText state{};
        read_proc_of_helper(kStat, state);
        has_met = core::find(state.view(), core::TextView{"(crucible-memory) D "}).is_some();
    }
    core::report(core::Sink::Err, "the end comes {} the registration\n",
                 has_met ? core::TextView{"inside of"} : core::TextView{"after"});
}

// The bits of the signals 4, 5, 7, 8, 11 and 31 are zero in the mask of the helper.  The kernel never blocks 9
// and 19, and the door leaves 32 and 33 to the C library.  The abort, 6, is blocked.
void helper_blocks_each_signal_but_a_fault() noexcept {
    MaskText const before = own_blocked_signals();
    Spans held{};
    ProcText of_helper{};
    read_proc_of_started_helper(kStatus, held, of_helper);
    CRUCIBLE_TEST_ASSERT(kTest, has_own_blocked_signals(before));
    MaskText const blocked = blocked_signals_of(of_helper.view());
    CRUCIBLE_TEST_ASSERT(kTest, blocked.view() == core::TextView{"fffffffe3ffbfa27"});
}

// The starter blocks the signals of a fault, and the helper opens its own.
void helper_opens_the_signals_of_a_fault() noexcept {
    os::SignalMask const faults = os::SignalMask::of(os::SignalNumber::illegal_instruction)
                                      .with(os::SignalNumber::breakpoint_trap)
                                      .with(os::SignalNumber::bus_error)
                                      .with(os::SignalNumber::floating_point)
                                      .with(os::SignalNumber::segmentation_fault)
                                      .with(os::SignalNumber::bad_system_call);
    static_cast<void>(
        os::change_signal_mask(::fixy::signal::mint_test_signal_key(kTest), os::SignalMaskChange::block, faults)
            .expect("the kernel blocks the signals of a fault"));
    helper_blocks_each_signal_but_a_fault();
}

// The CPUs that a thread can use, from the text of its status.
[[nodiscard]] core::TextView allowed_cpus_of(core::TextView status) noexcept {
    constexpr core::TextView kKey{"\nCpus_allowed_list:\t"};
    std::size_t const at = ::fixy::find(status, kKey).expect("a status has the list of the allowed CPUs");
    core::TextView const rest = status.suffix_after(at + kKey.size());
    return rest.prefix_up_to(::fixy::find(rest, '\n').value_or(rest.size()));
}

[[nodiscard]] AffinityMask read_own_cpus() noexcept {
    namespace sc = ::fixy::atom::syscall;
    return ::fixy::sched::read_affinity(grant_setter(),
                                        ::fixy::mint_grant_key<sc::SyscallId::sched_getaffinity>(grant_setter()))
        .expect("the kernel gives the CPUs of the thread");
}

// Pins the calling thread to the CPU on which it runs, until the end of the case, which ends its process.
::fixy::CpuIndex pin_to_one_cpu() noexcept {
    namespace sc = ::fixy::atom::syscall;
    ::fixy::CpuIndex const here = ::fixy::sched::read_current_cpu(grant_setter()).expect("the kernel gives the CPU");
    ::fixy::sched::apply_affinity_to_cpu(grant_setter(),
                                         ::fixy::mint_grant_key<sc::SyscallId::sched_getaffinity>(grant_setter()),
                                         ::fixy::mint_grant_key<sc::SyscallId::sched_setaffinity>(grant_setter()), here)
        .expect("the thread can use the CPU on which it runs")
        .keep();
    return here;
}

// Starts the helper.  Then the calling thread takes the expected CPUs, and the kernel must list the same ones for
// both threads.
void require_cpus_of_helper(AffinityMask const& expected) noexcept {
    namespace sc = ::fixy::atom::syscall;
    Spans held{};
    ProcText of_helper{};
    read_proc_of_started_helper(kStatus, held, of_helper);
    ::fixy::sched::change_affinity_to_mask(
        grant_setter(), ::fixy::mint_grant_key<sc::SyscallId::sched_setaffinity>(grant_setter()), expected)
        .expect("the thread can use the CPUs of its process");
    ProcText own{};
    read_proc(os::AbsoluteCText{"/proc/thread-self/status"}, own);
    CRUCIBLE_TEST_ASSERT(kTest, allowed_cpus_of(of_helper.view()) == allowed_cpus_of(own.view()));
}

// The starter has one CPU, and the helper has each other CPU of the process.
void helper_has_the_other_cpus_of_the_process() noexcept {
    AffinityMask const of_process = read_own_cpus();
    AffinityMask const others = of_process.without(pin_to_one_cpu());
    require_cpus_of_helper(others.is_empty() ? of_process : others);
}

// The parent pins itself after its start, and then it forks.  The child starts with the one CPU, and so does
// its helper.
void helper_of_a_child_has_the_cpus_of_the_child() noexcept {
    static_cast<void>(pin_to_one_cpu());
    require_clean_child([] noexcept {
        require_cpus_of_helper(read_own_cpus());
        pages::set_memory_helper(grant_setter(), MemoryHelper::off);
    });
}

// The address space of the process, from the text of its status.
[[nodiscard]] ::fixy::ByteCount address_space_of_process() noexcept {
    constexpr core::TextView kKey{"\nVmSize:"};
    ProcText status{};
    read_proc(os::AbsoluteCText{"/proc/self/status"}, status);
    std::size_t const at = ::fixy::find(status.view(), kKey).expect("a status has the size of the address space");
    std::size_t kibibytes = 0;
    for (char const character : status.view().suffix_after(at + kKey.size())) {
        if (character == '\n') break;
        if (character >= '0' && character <= '9')
            kibibytes = 10 * kibibytes + core::wrapping_narrow<std::size_t>(character - '0');
    }
    return ::fixy::ByteCount{kibibytes << 10};
}

// The setting starts the helper here, and not a take, so the address space of the start stands alone.  The C
// library can grow its heap for the record of the thread.  A sanitizer adds maps of its own.
void a_start_adds_a_small_stack() noexcept {
    set_helper(MemoryHelper::off, 3600000 * kMillisecond);
    Spans held{};
    take_spans(held, kSpansPastTheLimit);
    ::fixy::ByteCount const before = address_space_of_process();
    pages::set_memory_helper(grant_setter(), MemoryHelper::on);
    CRUCIBLE_TEST_ASSERT(kTest, has_memory_helper() && count_starts() == 1);
    [[maybe_unused]] std::size_t const added = address_space_of_process().raw() - before.raw();
#if !defined(__SANITIZE_ADDRESS__) && !defined(__SANITIZE_THREAD__)
    constexpr std::size_t kHeapOfCLibrary = std::size_t{256} << 10;
    CRUCIBLE_TEST_ASSERT(kTest, added >= pages::kHelperStackBytes.raw()
                                    && added <= pages::kHelperStackBytes.raw() + kHeapOfCLibrary);
#endif
}

void refused_start_comes_again() noexcept {
    CRUCIBLE_TEST_ASSERT(kTest, ::test_thread_limit::limit_threads_to_one());
    MaskText const before = own_blocked_signals();
    set_helper(MemoryHelper::on, kMillisecond);
    Spans spans{};
    take_spans(spans, kSpansPastTheLimit);
    CRUCIBLE_TEST_ASSERT(kTest, count_refused_starts() == 1 && !has_memory_helper());
    CRUCIBLE_TEST_ASSERT(kTest, has_own_blocked_signals(before));
    // The next start comes past these 12 MiB and 10 MiB more, so with the sixth span.
    take_spans(spans, 2);
    CRUCIBLE_TEST_ASSERT(kTest, count_refused_starts() == 1);
    take_spans(spans, 1);
    CRUCIBLE_TEST_ASSERT(kTest, count_refused_starts() == 2);
    CRUCIBLE_TEST_ASSERT(kTest, count_starts() == 0 && !has_memory_helper());
}

// The word of a line whose words have one blank between them, from 0.  Complexity: linear in the line.
[[nodiscard]] core::TextView word_of(core::TextView line, std::size_t position) noexcept {
    core::TextView rest = line;
    for (std::size_t passed = 0; passed < position; ++passed)
        rest = rest.suffix_after(::fixy::find(rest, ' ').expect("the line has the word") + 1);
    return rest.prefix_up_to(::fixy::find(rest, ' ').value_or(rest.size()));
}

// The helper has the policy of its starter.  A thread with SCHED_IDLE may not start one with SCHED_OTHER, and a
// thread with SCHED_BATCH can, so the second one shows that the start states no policy of its own.  Only the thread
// of the take that starts the helper has the policy, because a busy host gives SCHED_IDLE almost no time.  The helper
// sleeps for an hour for the same reason.
void helper_takes_the_policy_of_its_starter(int policy, core::TextView number) noexcept {
    set_helper(MemoryHelper::on, 3600000 * kMillisecond);
    Spans held{};
    take_spans(held, kSpansPastTheLimit - 1);
    ::fixy::thread::run_joined_raw_probe(
        grant_setter(), kTest, "the thread starts the helper of the process on purpose",
        ::fixy::thread::ThreadOptions{},
        [policy] noexcept {
            os::KernelSchedAttr attributes{};
            attributes.policy = core::narrow<std::uint32_t>(policy).expect("a policy is a small number");
            ::fixy::sched::apply_sched_attributes(
                grant_setter(), ::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::sched_setattr>(grant_setter()),
                attributes)
                .expect("a thread can take a policy that is no real-time one");
            static_cast<void>(take_unread_span());
        })
        .expect("the host starts the thread of the case");
    ProcText stat{};
    wait_for_proc_of_helper(kStat, stat);
    // The name of the thread holds no blank, so the policy is the word 40 from 0.
    CRUCIBLE_TEST_ASSERT(kTest, word_of(stat.view(), 40) == number);
}

// The slice of a thread from the text of its file sched, or an empty text when the kernel does not tell it.
[[nodiscard]] core::TextView slice_of(core::TextView sched) noexcept {
    constexpr core::TextView kKey{"\nse.slice"};
    for (std::size_t const at : ::fixy::find(sched, kKey)) {
        core::TextView const rest = sched.suffix_after(at + kKey.size());
        core::TextView const line = rest.prefix_up_to(::fixy::find(rest, '\n').value_or(rest.size()));
        std::size_t blanks = line.size();
        while (blanks != 0 && line.suffix_after(blanks - 1).prefix_up_to(1) != core::TextView{" "})
            --blanks;
        return line.suffix_after(blanks);
    }
    return core::TextView{};
}

// The helper sleeps with the slice of each other thread, and it has one of 0.1 ms in a turn.  The case asks the kernel for
// the same slice for its own thread too, so a kernel that gives no such slice skips the case.
void helper_has_the_shortest_slice_in_a_turn() noexcept {
    constexpr core::TextView kShortest{"100000"};
    ProcText before{};
    read_proc(os::AbsoluteCText{"/proc/thread-self/sched"}, before);
    Spans held{};
    ProcText of_helper{};
    // The first sleep of this helper takes 50 ms.
    read_proc_of_started_helper(kSched, held, of_helper);
    os::KernelSchedAttr attributes{};
    attributes.runtime_ns = 100000;
    bool const is_taken =
        ::fixy::sched::apply_sched_attributes(
            grant_setter(), ::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::sched_setattr>(grant_setter()),
            attributes)
            .is_ok();
    ProcText own{};
    read_proc(os::AbsoluteCText{"/proc/thread-self/sched"}, own);
    if (!is_taken || slice_of(own.view()) != kShortest) {
        core::report(core::Sink::Err, "[skipped] the kernel gives a thread no slice of its own\n");
        return;
    }
    CRUCIBLE_TEST_ASSERT(kTest, slice_of(before.view()) != kShortest);
    CRUCIBLE_TEST_ASSERT(kTest, slice_of(of_helper.view()) == slice_of(before.view()));
    // With a decay time of 1 us, the next helper spends much of its time in turns.
    pages::set_memory_helper(grant_setter(), MemoryHelper::off);
    set_helper(MemoryHelper::on, 1000);
    wait_until([&of_helper, kShortest] noexcept {
        read_proc_of_helper(kSched, of_helper);
        return slice_of(of_helper.view()) == kShortest;
    });
}

void helper_waits_for_a_purger_of_the_program() noexcept {
    set_helper(MemoryHelper::on, kMillisecond);
    {
        Spans spans{};
        take_spans(spans, kSpansPastTheLimit);
        CRUCIBLE_TEST_ASSERT(kTest, count_starts() == 1);
        // A step of the helper can hold the claim, so the program asks again.
        ::fixy::Option<::fixy::Box<pages::HostChunkPurger>> purger{};
        wait_until([&purger] noexcept {
            purger = pages::mint_host_chunk_purger(kTest, pages::kHostChunkDecay);
            return purger.is_some();
        });
        // These takes map memory far past the limit, and the helper lives through some refused claims.
        take_spans(spans, kMostSpans - kSpansPastTheLimit);
        static_cast<void>(
            ::fixy::time::mint_bounded_sleep<20 * kMillisecond>(grant_setter()).sleep_for(20 * kMillisecond));
        while (spans.take_last().is_some()) {}
        CRUCIBLE_TEST_ASSERT(kTest, count_starts() == 1 && has_memory_helper());
    }
    // The purger ended in the line before, and the program takes no memory from here on.
    wait_until([] noexcept { return !has_memory_helper(); });
    CRUCIBLE_TEST_ASSERT(kTest, count_starts() == 1);
    CRUCIBLE_TEST_ASSERT(kTest, is_memory_back());
}

void settings_meet_takes() noexcept {
    constexpr std::uint32_t kRounds = 60;
    set_helper(MemoryHelper::on, kMillisecond / 10);
    auto const take = [] noexcept {
        for (std::uint32_t round = 0; round < kRounds; ++round)
            take_and_give(kSpansPastTheLimit);
    };
    auto const change = [] noexcept {
        for (std::uint32_t round = 0; round < kRounds; ++round)
            pages::set_memory_helper(grant_setter(), round % 2 == 0 ? MemoryHelper::off : MemoryHelper::on);
    };
    ::fixy::thread::run_joined_raw_probe(
        grant_setter(), kTest, "the threads share the helper of the process on purpose",
        ::fixy::thread::ThreadOptions{}, [take] noexcept { take(); }, [take] noexcept { take(); },
        [change] noexcept { change(); }, [change] noexcept { change(); })
        .expect("the host starts the four threads of the case");
    // Each call ended, so each take past an armed limit has its answer.  A helper at its end can have the limit
    // armed for a moment, until its last look.
    wait_until([] noexcept { return !alloc::process_held_memory.is_past_limit(); });
    pages::set_memory_helper(grant_setter(), MemoryHelper::on);
    wait_until([] noexcept { return is_memory_back() && !has_memory_helper(); });
    pages::set_memory_helper(grant_setter(), MemoryHelper::off);
    CRUCIBLE_TEST_ASSERT(kTest, !has_memory_helper());
}

// The threads of a case that begin and end each round together.
class Meeting final {
public:
    explicit constexpr Meeting(std::uint32_t threads) noexcept : threads_{threads} {}

    void meet() noexcept {
        std::uint32_t const round = round_.load_acquire();
        if (arrived_.fetch_add_acq_rel(1) + 1 == threads_) {
            arrived_.store_release(0);
            round_.store_release(round + 1);
            return;
        }
        // A sleep would end the alignment of the threads, so a wait for a thread that lost its CPU is a spin too.
        for (std::uint32_t looks = 1; round_.load_acquire() == round; ++looks) {
            if (looks % kMostLooks == 0) tell_near_the_end();
            CRUCIBLE_SPIN_PAUSE;
        }
    }

private:
    core::Atomic<std::uint32_t> arrived_{0};
    core::Atomic<std::uint32_t> round_{0};
    std::uint32_t const threads_;
};

// The rounds of one child of a case.
struct Rounds final {
    std::uint32_t first = 0;
    std::uint32_t end = 0;
};

// The purger of the program, which a case uses to make each next take map or take a purged span.
[[nodiscard]] ::fixy::Box<pages::HostChunkPurger> own_the_purger() noexcept {
    return pages::mint_host_chunk_purger(kTest, pages::kHostChunkDecay).expect("no helper of the case holds the claim");
}

// A take can pass the next limit just after a different thread armed it for a refused start.  That thread still
// has the turn then, so it looks again.  The turn ends sooner than a whole take counts its bytes.  So one thread
// waits for the count of the refusal, which comes just before the arm, and then it only counts the bytes of a take.
// The pauses between the two move the count over the end of the turn.  No take comes after the count, so the bytes
// stay past the limit when nobody looks again.  The distance of the two cores decides how often the count meets the
// turn.  In an optimized build it seldom does, because the turn ends before the other thread sees the refusal.
void count_of_a_take_meets_a_refused_start() noexcept {
    constexpr std::uint32_t kRounds = 256;
    constexpr std::uint32_t kMostPauses = 4;
    constexpr ::fixy::ByteCount kTaken{kWideSpanBytes};
    Meeting meeting{2};
    ::fixy::Box<pages::HostChunkPurger> purger = own_the_purger();
    ::fixy::thread::run_joined_raw_probe(
        grant_setter(), kTest, "the threads share the helper of the process on purpose",
        ::fixy::thread::ThreadOptions{},
        [&meeting, &purger] noexcept {
            meeting.meet();
            // The other thread limits the threads here.
            meeting.meet();
            for (std::uint32_t round = 0; round < kRounds; ++round) {
                static_cast<void>(purger->trim(kTest));
                pages::set_memory_helper(grant_setter(), MemoryHelper::on);
                static_cast<void>(take_unread_span(kWideSpanBytes));
                meeting.meet();
                // The other thread looks at the limit here, and then it takes its bytes back.
                meeting.meet();
            }
        },
        [&meeting] noexcept {
            // Both threads run after this meeting, so the limit refuses the helper alone.
            meeting.meet();
            CRUCIBLE_TEST_ASSERT(kTest, ::test_thread_limit::limit_threads_to_one());
            std::uint64_t refused = count_refused_starts();
            meeting.meet();
            for (std::uint32_t round = 0; round < kRounds; ++round) {
                present_round.store_release(round);
                while (count_refused_starts() == refused)
                    CRUCIBLE_SPIN_PAUSE;
                spin_for(round % kMostPauses);
                alloc::process_held_memory.note_mapped(kTaken);
                meeting.meet();
                bool const is_answered = !alloc::process_held_memory.is_past_limit();
                if (!is_answered) report_state("nobody looked again after the count of a take");
                CRUCIBLE_TEST_ASSERT(kTest, is_answered);
                alloc::process_held_memory.note_returned(kTaken);
                refused = count_refused_starts();
                meeting.meet();
            }
        })
        .expect("the host starts the two threads of the case");
    CRUCIBLE_TEST_ASSERT(kTest, count_starts() == 0 && count_refused_starts() >= kRounds);
}

// The same with whole takes.  Each round has one take beside a refused start and no take after it.  In each even
// round, the thread of that take counts the pauses up to the refusal.  In the next round, it takes at about that time.
// The take seldom meets the turn, so these rounds hold the path of a whole take, and the case before finds a turn that
// does not look again.
void take_meets_a_refused_start() noexcept {
    constexpr std::uint32_t kRounds = 100;
    // The take itself needs some pauses before it counts its bytes.
    constexpr std::uint32_t kMostLead = 128;
    Meeting meeting{2};
    ::fixy::Box<pages::HostChunkPurger> purger = own_the_purger();
    auto const run_rounds = [&meeting](auto const& before_each) noexcept {
        // Both threads run now, so the limit refuses the helper alone.
        meeting.meet();
        CRUCIBLE_TEST_ASSERT(kTest, ::test_thread_limit::limit_threads_to_one());
        for (std::uint32_t round = 0; round < kRounds; ++round) {
            before_each(round);
            alloc::NodeSpan const span = take_unread_span(kWideSpanBytes);
            // A take would clear a span that the other thread gave back in this round.
            meeting.meet();
        }
    };
    ::fixy::thread::run_joined_raw_probe(
        grant_setter(), kTest, "the threads share the helper of the process on purpose",
        ::fixy::thread::ThreadOptions{},
        [&meeting, run_rounds] noexcept {
            std::uint32_t pauses = 0;
            run_rounds([&meeting, &pauses](std::uint32_t round) noexcept {
                meeting.meet();
                std::uint64_t const refused = count_refused_starts();
                meeting.meet();
                if (round % 2 != 0) return spin_for(::fixy::saturating_sub(pauses, round / 2 % kMostLead));
                for (pauses = 0; count_refused_starts() == refused; ++pauses)
                    CRUCIBLE_SPIN_PAUSE;
            });
        },
        [&meeting, &purger, run_rounds] noexcept {
            run_rounds([&meeting, &purger](std::uint32_t round) noexcept {
                present_round.store_release(round);
                // Both threads gave their spans back before this meeting.
                meeting.meet();
                CRUCIBLE_TEST_ASSERT(kTest, !alloc::process_held_memory.is_past_limit());
                static_cast<void>(purger->trim(kTest));
                pages::set_memory_helper(grant_setter(), MemoryHelper::on);
                meeting.meet();
            });
        })
        .expect("the host starts the two threads of the case");
    CRUCIBLE_TEST_ASSERT(kTest, !alloc::process_held_memory.is_past_limit());
    CRUCIBLE_TEST_ASSERT(kTest, count_starts() == 0 && count_refused_starts() >= kRounds);
}

// One thread turns the helper off, one turns it on, and one takes.  The take can pass the limit while the first
// one has the turn for its join, so that thread looks again after it.
void take_meets_the_join_of_off(Rounds rounds) noexcept {
    constexpr std::uint32_t kMostPauses = 4000;
    Meeting meeting{3};
    ::fixy::Box<pages::HostChunkPurger> purger = own_the_purger();
    auto const run_rounds = [&meeting, rounds](auto const& body) noexcept {
        for (std::uint32_t round = rounds.first; round < rounds.end; ++round) {
            meeting.meet();
            body(round);
            meeting.meet();
        }
    };
    ::fixy::thread::run_joined_raw_probe(
        grant_setter(), kTest, "the threads share the helper of the process on purpose",
        ::fixy::thread::ThreadOptions{},
        [run_rounds] noexcept {
            run_rounds([](std::uint32_t) noexcept { pages::set_memory_helper(grant_setter(), MemoryHelper::off); });
        },
        [run_rounds] noexcept {
            run_rounds([](std::uint32_t round) noexcept {
                spin_for(round % 7);
                pages::set_memory_helper(grant_setter(), MemoryHelper::on);
            });
        },
        [&meeting, &purger, rounds] noexcept {
            for (std::uint32_t round = rounds.first; round < rounds.end; ++round) {
                present_round.store_release(round);
                // The helper of this round, and one free span whose take counts again.
                static_cast<void>(purger->trim(kTest));
                pages::set_memory_helper(grant_setter(), MemoryHelper::on);
                static_cast<void>(take_unread_span(kWideSpanBytes));
                static_cast<void>(purger->trim(kTest));
                meeting.meet();
                // A little later in each round, so the rounds meet each part of the end of the helper.
                spin_for(round % kMostPauses);
                static_cast<void>(take_unread_span(kWideSpanBytes));
                meeting.meet();
                // A helper at its end can have the limit armed until its last look.
                wait_until([] noexcept { return !alloc::process_held_memory.is_past_limit(); });
            }
        })
        .expect("the host starts the three threads of the case");
}

// Each case ends its helper, because ThreadSanitizer reports a thread that nobody joined.
template <class Body>
void run_case(core::TextView name, Body body) noexcept {
    require_clean_child([body] noexcept {
        body();
        pages::set_memory_helper(grant_setter(), MemoryHelper::off);
    });
    core::report(core::Sink::Out, "  {}: PASSED\n", name);
}

// Runs the rounds of a case in some children at one time, and each child goes on where the one before it ends.  The
// threads of a round wait for each other, and beside a busy host each wait lasts as long as the turns of other threads.
// So one child with all rounds could run as long as kLongestCase.
template <std::uint32_t kRounds, class Body>
void run_case_side_by_side(core::TextView name, Body body) noexcept {
    constexpr std::uint32_t kChildren = 4;
    constexpr std::uint32_t kRoundsOfChild = kRounds / kChildren;
    static_assert(kRoundsOfChild * kChildren == kRounds);
    core::FixedList<fp::Child, kChildren> children{};
    for (std::uint32_t child = 0; child < kChildren; ++child) {
        Rounds const rounds{.first = child * kRoundsOfChild, .end = (child + 1) * kRoundsOfChild};
        static_cast<void>(children
                              .append(fp::spawn_child(kTest,
                                                      [body, rounds] noexcept {
                                                          body(rounds);
                                                          pages::set_memory_helper(grant_setter(), MemoryHelper::off);
                                                      })
                                          .expect("the test starts a child"))
                              .expect("the list has room for each child"));
    }
    for (std::uint32_t child = 0; child < kChildren; ++child)
        require_clean_end(children.take_last().expect("the list has a child for each turn"));
    core::report(core::Sink::Out, "  {}: PASSED\n", name);
}

}  // namespace

int main() {
    run_case("helper_starts_past_the_limit", [] noexcept { helper_starts_past_the_limit(); });
    run_case("helper_returns_chunks_and_takes_no_slot", [] noexcept { helper_returns_chunks_and_takes_no_slot(); });
    run_case("no_take_is_lost_at_the_end", [] noexcept { no_take_is_lost_at_the_end(); });
    run_case("setting_off_starts_none", [] noexcept { setting_off_starts_none(); });
    run_case("setting_off_wakes_the_helper", [] noexcept { setting_off_wakes_the_helper(); });
    run_case("setting_off_waits_for_the_registration", [] noexcept {
        Spans held{};
        meet_the_registration_of_the_barrier(held);
        pages::set_memory_helper(grant_setter(), MemoryHelper::off);
        CRUCIBLE_TEST_ASSERT(kTest, !has_memory_helper());
    });
#if !defined(__SANITIZE_THREAD__)
    // The end of the child is the one of its process, with the helper in the middle of its work.
    require_clean_child([] noexcept {
        Spans held{};
        meet_the_registration_of_the_barrier(held);
        fp::exit_now(kTest, 0);
    });
    core::report(core::Sink::Out, "  process_ends_in_the_registration: PASSED\n");
#endif
    run_case("helper_blocks_each_signal_but_a_fault", [] noexcept { helper_blocks_each_signal_but_a_fault(); });
    run_case("helper_opens_the_signals_of_a_fault", [] noexcept { helper_opens_the_signals_of_a_fault(); });
    run_case("helper_has_the_other_cpus_of_the_process", [] noexcept { helper_has_the_other_cpus_of_the_process(); });
    run_case("helper_of_a_child_has_the_cpus_of_the_child",
             [] noexcept { helper_of_a_child_has_the_cpus_of_the_child(); });
    run_case("a_start_adds_a_small_stack", [] noexcept { a_start_adds_a_small_stack(); });
    run_case("refused_start_comes_again", [] noexcept { refused_start_comes_again(); });
    run_case("refused_start_after_an_end", [] noexcept { refused_start_after_an_end(); });
    run_case("helper_of_an_idle_thread",
             [] noexcept { helper_takes_the_policy_of_its_starter(os::kSchedIdle, core::TextView{"5"}); });
    run_case("helper_of_a_batch_thread",
             [] noexcept { helper_takes_the_policy_of_its_starter(os::kSchedBatch, core::TextView{"3"}); });
    run_case("helper_has_the_shortest_slice_in_a_turn", [] noexcept { helper_has_the_shortest_slice_in_a_turn(); });
    run_case("helper_waits_for_a_purger_of_the_program", [] noexcept { helper_waits_for_a_purger_of_the_program(); });
    run_case("settings_meet_takes", [] noexcept { settings_meet_takes(); });
    run_case("count_of_a_take_meets_a_refused_start", [] noexcept { count_of_a_take_meets_a_refused_start(); });
    run_case("take_meets_a_refused_start", [] noexcept { take_meets_a_refused_start(); });
    run_case_side_by_side<4000>("take_meets_the_join_of_off",
                                [](Rounds rounds) noexcept { take_meets_the_join_of_off(rounds); });
    ::fixy::check::pass(kTest, "test_os_memory_helper: PASSED\n");
    return 0;
}
