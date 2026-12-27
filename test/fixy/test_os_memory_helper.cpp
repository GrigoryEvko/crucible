// The memory helper of the process (fixy/os/MemoryHelper.h).  Each case runs in a child of its own,
// because a process has one helper.
//
//   - A take past the limit starts the helper, a take below it starts none, and the helper ends when
//     the free memory went back.  The next takes past the limit start it again.
//   - A take of a chunk starts it too, and it returns the chunks of a heap.  It takes no thread slot.
//   - Takes that pass the limit at the end of a helper: their memory goes back with no later take.
//   - With the setting off, no take starts it, and a change to off ends one that runs.  A change to on
//     starts it at once when the allocator holds more than the limit.
//   - A start that the host refuses comes again after 10 MiB more, and each take still gets its span.
//   - A thread with the policy SCHED_IDLE starts the helper.
//   - A purger of the program gets the claim while the helper sleeps.  The helper stays, and no take starts a
//     second one.  After the end of that purger, the free memory goes back with no take of the program.
//   - Threads that take, and threads that change the setting, at one time.  After the last change to on, the
//     free memory goes back.
//   - The helper blocks each signal but the ones of a fault.  The starter has its own mask after a start and
//     after a refused start.
//
// A wait of a case ends when the helper did its work, and it has a bound so that a stop of the helper
// fails the case.  The parent ends a child that runs longer than kLongestCase, and the case then fails.

#include <fixy/os/MemoryHelper.h>

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/ChunkPurger.h>
#include <fixy/os/GrantKey.h>
#include <fixy/os/Process.h>
#include <fixy/os/Sched.h>
#include <fixy/os/ThreadTasks.h>
#include <fixy/os/Time.h>
#include <foundation/ThreadSlot.h>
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
#include <foundation/os/SchedWords.h>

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
using pages::has_memory_helper;
using pages::MemoryHelper;

constexpr ::fixy::TestRunnerCtx kTest{eff::testing::test()};
constexpr ::fixy::BgLoadCtx kSetter{eff::testing::bg()};

constexpr std::uint64_t kMillisecond = 1000000;
constexpr std::size_t kSpanBytes = std::size_t{4} << 20;
constexpr std::uint8_t kStamp = 0x5a;
constexpr std::uint32_t kMostWaits = 30000;
constexpr fp::WaitLimit kLongestCase{60000};

// The spans of a case.  The third one makes the held bytes pass kHelperStartBytes.
constexpr std::size_t kSpansPastTheLimit = 3;
constexpr std::size_t kMostSpans = 16;
using Spans = core::FixedList<alloc::NodeSpan, kMostSpans>;
static_assert(kSpansPastTheLimit * kSpanBytes > pages::kHelperStartBytes.raw()
              && (kSpansPastTheLimit - 1) * kSpanBytes < pages::kHelperStartBytes.raw());

[[nodiscard]] alloc::NodeSpan take_unread_span() noexcept {
    alloc::SpanRequest const request{::fixy::ByteCount{kSpanBytes}, os::Placement{}};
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

[[nodiscard]] std::uint64_t count_starts() noexcept { return pages::memory_helper_counts().starts; }
[[nodiscard]] std::uint64_t count_refused_starts() noexcept { return pages::memory_helper_counts().refused_starts; }

[[nodiscard]] bool is_memory_back() noexcept { return alloc::process_held_memory.held() < pages::kHelperEndBytes; }

template <class Condition>
void wait_until(Condition const& condition) noexcept {
    auto const sleeper = ::fixy::time::mint_bounded_sleep<kMillisecond>(kSetter);
    for (std::uint32_t waits = 0; !condition(); ++waits) {
        CRUCIBLE_TEST_ASSERT(kTest, waits < kMostWaits && "the helper did not do its work");
        static_cast<void>(sleeper.sleep_for(kMillisecond));
    }
}

void set_helper(MemoryHelper setting, std::uint64_t decay) noexcept {
    pages::set_memory_helper_decay(kTest, os::Nanoseconds{decay});
    pages::set_memory_helper(kSetter, setting);
}

template <class Body>
void require_clean_child(Body body) noexcept {
    fp::Child child = fp::spawn_child(kTest, std::move(body)).expect("the test starts a child");
    fp::ChildReport const report =
        fp::wait_within(std::move(child), kLongestCase).expect("the test waits for its child");
    bool const is_clean = report.is_exit_with(0);
    if (!is_clean) core::report(core::Sink::Err, "the child wrote:\n{}\n", report.output());
    CRUCIBLE_TEST_ASSERT(kTest, is_clean);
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
    wait_until([] noexcept { return !has_memory_helper(); });
    CRUCIBLE_TEST_ASSERT(kTest, is_memory_back());
    // The last helper can be in the tail of its thread, and the start waits for it.
    Spans spans{};
    take_spans(spans, kSpansPastTheLimit);
    CRUCIBLE_TEST_ASSERT(kTest, count_starts() == 2);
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
    ::fixy::thread::run_joined_raw_probe(kSetter, kTest, "the thread starts the helper of the process on purpose",
                                         ::fixy::thread::ThreadOptions{}, [] noexcept { start_with_blocks(); })
        .expect("the host starts the thread of the case");
    wait_until([] noexcept { return !has_memory_helper(); });
    CRUCIBLE_TEST_ASSERT(kTest, is_memory_back());
    CRUCIBLE_TEST_ASSERT(kTest, ::foundation::thread_slot_high_water() == slots);
}

// Takes three spans and gives them back with no write to their pages, so the takes come close together.
void pass_the_limit() noexcept {
    Spans spans{};
    for (std::size_t taken = 0; taken < kSpansPastTheLimit; ++taken)
        static_cast<void>(spans.append(take_unread_span()).expect("the list has room for three spans"));
}

// The count falls below the end of the helper in the last step.  The helper then looks at the count, lets the
// takes start the next helper, and ends.  Each round takes a little later after that fall, so the rounds
// meet each part of the end.  No take comes after a round, so only a helper gives its memory back.
void no_take_is_lost_at_the_end() noexcept {
    constexpr std::uint32_t kRounds = 2000;
    constexpr std::uint32_t kMostPauses = 200;
    set_helper(MemoryHelper::on, kMillisecond / 20);
    for (std::uint32_t round = 0; round < kRounds; ++round) {
        pass_the_limit();
        for (std::uint32_t looks = 0; !is_memory_back() && looks < 100000000; ++looks)
            CRUCIBLE_SPIN_PAUSE;
        for (std::uint32_t pauses = 0; pauses < round % kMostPauses; ++pauses)
            CRUCIBLE_SPIN_PAUSE;
        pass_the_limit();
        wait_until([] noexcept { return is_memory_back(); });
    }
}

void setting_off_starts_none() noexcept {
    set_helper(MemoryHelper::off, kMillisecond);
    take_and_give(2 * kSpansPastTheLimit);
    CRUCIBLE_TEST_ASSERT(kTest, count_starts() == 0 && !has_memory_helper());
    // The spans are free, and the program at rest takes no more.
    pages::set_memory_helper(kSetter, MemoryHelper::on);
    CRUCIBLE_TEST_ASSERT(kTest, count_starts() == 1);
    pages::set_memory_helper(kSetter, MemoryHelper::off);
    CRUCIBLE_TEST_ASSERT(kTest, !has_memory_helper());
}

using StatusText = core::FixedText<4096>;

// The status of one thread.  A thread that ended before the read gives an empty text.
void read_status(os::AbsoluteCText path, StatusText& text) noexcept {
    static_cast<void>(os::read_file(eff::testing::test().io, eff::testing::test().block, path, text));
}

// The status of the helper, or an empty text before the thread has its name.
void read_status_of_helper(StatusText& found) noexcept {
    os::for_each_entry(eff::testing::test().io, eff::testing::test().block, eff::testing::test().nondet,
                       "/proc/self/task",
                       [&found](os::DirectoryEntry const& entry) noexcept {
                           auto const path = os::join_absolute_path<320>(core::TextLiteral{"proc/self/task/"},
                                                                         entry.name(), core::TextLiteral{"/status"});
                           StatusText status{};
                           read_status(path.c_text(), status);
                           if (!core::starts_with(status.view(), "Name:\tcrucible-memory\n")) return os::Visit::proceed;
                           found = status;
                           return os::Visit::stop;
                       })
        .expect("the kernel lists the threads of the process");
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
    StatusText own{};
    read_status(os::AbsoluteCText{"/proc/thread-self/status"}, own);
    return blocked_signals_of(own.view());
}

[[nodiscard]] bool has_own_blocked_signals(MaskText const& expected) noexcept {
    MaskText const own = own_blocked_signals();
    return own.view() == expected.view();
}

// The bits of the signals 4, 5, 6, 7, 8, 11 and 31 are zero in the mask of the helper.  The kernel never blocks 9
// and 19, and the door leaves 32 and 33 to the C library.
void helper_blocks_each_signal_but_a_fault() noexcept {
    MaskText const before = own_blocked_signals();
    set_helper(MemoryHelper::on, 50 * kMillisecond);
    Spans held{};
    take_spans(held, kSpansPastTheLimit);
    CRUCIBLE_TEST_ASSERT(kTest, count_starts() == 1);
    CRUCIBLE_TEST_ASSERT(kTest, has_own_blocked_signals(before));
    StatusText of_helper{};
    wait_until([&of_helper] noexcept {
        read_status_of_helper(of_helper);
        return of_helper.size() != 0;
    });
    MaskText const blocked = blocked_signals_of(of_helper.view());
    CRUCIBLE_TEST_ASSERT(kTest, blocked.view() == core::TextView{"fffffffe3ffbfa07"});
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

// The kernel lets a thread with the policy SCHED_IDLE start no thread with SCHED_OTHER.
void idle_thread_starts_the_helper() noexcept {
    os::KernelSchedAttr attributes{};
    attributes.policy = static_cast<std::uint32_t>(os::kSchedIdle);
    ::fixy::sched::apply_sched_attributes(
        kSetter, ::fixy::mint_grant_key<::fixy::atom::syscall::SyscallId::sched_setattr>(kSetter), attributes)
        .expect("a thread can take the policy SCHED_IDLE");
    set_helper(MemoryHelper::on, kMillisecond);
    pass_the_limit();
    CRUCIBLE_TEST_ASSERT(kTest, count_starts() == 1 && count_refused_starts() == 0);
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
        static_cast<void>(::fixy::time::mint_bounded_sleep<20 * kMillisecond>(kSetter).sleep_for(20 * kMillisecond));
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
            pages::set_memory_helper(kSetter, round % 2 == 0 ? MemoryHelper::off : MemoryHelper::on);
    };
    ::fixy::thread::run_joined_raw_probe(
        kSetter, kTest, "the threads share the helper of the process on purpose", ::fixy::thread::ThreadOptions{},
        [take] noexcept { take(); }, [take] noexcept { take(); }, [change] noexcept { change(); },
        [change] noexcept { change(); })
        .expect("the host starts the four threads of the case");
    pages::set_memory_helper(kSetter, MemoryHelper::on);
    wait_until([] noexcept { return is_memory_back() && !has_memory_helper(); });
    pages::set_memory_helper(kSetter, MemoryHelper::off);
    CRUCIBLE_TEST_ASSERT(kTest, !has_memory_helper());
}

// Each case ends its helper, because ThreadSanitizer reports a thread that nobody joined.
template <class Body>
void run_case(core::TextView name, Body body) noexcept {
    require_clean_child([body] noexcept {
        body();
        pages::set_memory_helper(kSetter, MemoryHelper::off);
    });
    core::report(core::Sink::Out, "  {}: PASSED\n", name);
}

}  // namespace

int main() {
    run_case("helper_starts_past_the_limit", [] noexcept { helper_starts_past_the_limit(); });
    run_case("helper_returns_chunks_and_takes_no_slot", [] noexcept { helper_returns_chunks_and_takes_no_slot(); });
    run_case("no_take_is_lost_at_the_end", [] noexcept { no_take_is_lost_at_the_end(); });
    run_case("setting_off_starts_none", [] noexcept { setting_off_starts_none(); });
    run_case("helper_blocks_each_signal_but_a_fault", [] noexcept { helper_blocks_each_signal_but_a_fault(); });
    run_case("refused_start_comes_again", [] noexcept { refused_start_comes_again(); });
    run_case("idle_thread_starts_the_helper", [] noexcept { idle_thread_starts_the_helper(); });
    run_case("helper_waits_for_a_purger_of_the_program", [] noexcept { helper_waits_for_a_purger_of_the_program(); });
    run_case("settings_meet_takes", [] noexcept { settings_meet_takes(); });
    ::fixy::check::pass(kTest, "test_os_memory_helper: PASSED\n");
    return 0;
}
