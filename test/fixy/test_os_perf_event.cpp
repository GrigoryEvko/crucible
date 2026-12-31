// The perf event door and the identity door, run against the kernel.
//
// The header of the perf event door holds the words and the record of the
// attributes of <linux/perf_event.h> with no include of it.  This file
// compares each word and the bytes of the record with the kernel header.  It
// also opens an event of the own process.  A host whose perf_event_paranoid
// is 2 or less opens it with no privilege, and a host with a stricter
// setting refuses it, so the check accepts the refusal of the kernel.  A
// type that no PMU has is refused on each host.  A counter that includes the
// children of the thread counts a thread that starts after the open, and a
// counter of the thread alone does not.  The times of a count tell an event
// that had to wait for a counter from one that did not.  A read whose two times
// come from two moments is no wait, so the door reads again.  The event of the CPU
// migrations counts each forced move, or the kernel refuses it.

#include "../door_keys.h"

#include <fixy/Core.h>
#include <fixy/os/Fs.h>
#include <fixy/os/GrantKey.h>
#include <fixy/os/Handle.h>
#include <fixy/os/PerfEvent.h>
#include <fixy/os/Process.h>
#include <fixy/os/Sched.h>
#include <fixy/os/Socket.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/Quarantine.h>

#include <fcntl.h>
#include <linux/perf_event.h>

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <utility>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/effects/Effect.h>

namespace {

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

}  // namespace

namespace eff = foundation::effects;
namespace perf = fixy::perf;
namespace process = fixy::process;

namespace {

// The id of the process and of the thread changes from run to run, so the
// two contexts hold Nondet.
using IoBlockCtx =
    eff::Ctx<eff::Test, eff::Row<eff::Effect::Test, eff::Effect::IO, eff::Effect::Block, eff::Effect::Nondet>>;
// A context that starts threads, for the check of the children.
using ThreadCtx =
    eff::Ctx<eff::Bg,
             eff::Row<eff::Effect::Bg, eff::Effect::Alloc, eff::Effect::IO, eff::Effect::Block, eff::Effect::Nondet>>;
using Errno = foundation::os::Errno;

// The words of the door are the words of the kernel header.
static_assert(perf::detail::kTypeHardware == PERF_TYPE_HARDWARE);
static_assert(perf::detail::kTypeSoftware == PERF_TYPE_SOFTWARE);
static_assert(perf::detail::kTypeTracepoint == PERF_TYPE_TRACEPOINT);
static_assert(perf::detail::kTypeHardwareCache == PERF_TYPE_HW_CACHE);
static_assert(perf::detail::kTypeRaw == PERF_TYPE_RAW);
static_assert(perf::detail::kCacheOperationRead == PERF_COUNT_HW_CACHE_OP_READ);
static_assert(perf::detail::kCacheResultMiss == PERF_COUNT_HW_CACHE_RESULT_MISS);
static_assert(perf::detail::kAttributesSize == PERF_ATTR_SIZE_VER0);
static_assert(perf::detail::kCloseOnExec == PERF_FLAG_FD_CLOEXEC);
static_assert(std::to_underlying(perf::HardwareEvent::instructions) == PERF_COUNT_HW_INSTRUCTIONS);
static_assert(std::to_underlying(perf::HardwareEvent::branch_misses) == PERF_COUNT_HW_BRANCH_MISSES);
static_assert(std::to_underlying(perf::SoftwareEvent::cpu_migrations) == PERF_COUNT_SW_CPU_MIGRATIONS);
static_assert(std::to_underlying(perf::SoftwareEvent::major_page_faults) == PERF_COUNT_SW_PAGE_FAULTS_MAJ);
static_assert(std::to_underlying(perf::SoftwareEvent::alignment_faults) == PERF_COUNT_SW_ALIGNMENT_FAULTS);
static_assert(std::to_underlying(perf::Cache::last_level) == PERF_COUNT_HW_CACHE_LL);
static_assert(std::to_underlying(perf::Cache::data_tlb) == PERF_COUNT_HW_CACHE_DTLB);
static_assert(perf::cache_read_miss(perf::Cache::data_tlb).config.raw()
              == (PERF_COUNT_HW_CACHE_DTLB | (PERF_COUNT_HW_CACHE_OP_READ << 8U)
                  | (PERF_COUNT_HW_CACHE_RESULT_MISS << 16U)));

// A count is whole only when its event had a counter for the whole enabled time.
// The test of the kernel below needs a host with a counter, and these need none.
inline constexpr perf::TimedCount kSharedCount{
    perf::PartialCount{.count = 7, .enabled = perf::EventTime{2}, .running = perf::EventTime{1}}};
inline constexpr perf::TimedCount kWholeCount{
    perf::PartialCount{.count = 7, .enabled = perf::EventTime{2}, .running = perf::EventTime{2}}};
static_assert(kSharedCount.whole().is_none() && kWholeCount.whole() == fixy::some(std::uint64_t{7}));
static_assert(kSharedCount.partial().count == 7 && kSharedCount.partial().running == perf::EventTime{1});

// An event that the kernel raises from its own code, and an event of a dynamic PMU,
// count both spaces.  Each other event counts user space alone.
static_assert(perf::software_event(perf::SoftwareEvent::cpu_migrations).space == perf::EventSpace::user_and_kernel);
static_assert(perf::dynamic_event(perf::PmuType{11}).space == perf::EventSpace::user_and_kernel);
static_assert(perf::software_event(perf::SoftwareEvent::major_page_faults).space == perf::EventSpace::user);
static_assert(perf::software_event(perf::SoftwareEvent::alignment_faults).space == perf::EventSpace::user);
static_assert(perf::hardware_event(perf::HardwareEvent::instructions).space == perf::EventSpace::user);
static_assert(perf::cache_read_miss(perf::Cache::last_level).space == perf::EventSpace::user);
static_assert(perf::processor_event(perf::EventConfig{0xCA}).space == perf::EventSpace::user);

// The record of the attributes has the first published layout of the kernel
// struct.
static_assert(sizeof(perf::detail::EventAttributes) == PERF_ATTR_SIZE_VER0);
static_assert(offsetof(perf::detail::EventAttributes, size) == offsetof(::perf_event_attr, size));
static_assert(offsetof(perf::detail::EventAttributes, config) == offsetof(::perf_event_attr, config));
static_assert(offsetof(perf::detail::EventAttributes, sample_period) == offsetof(::perf_event_attr, sample_period));
static_assert(offsetof(perf::detail::EventAttributes, sample_type) == offsetof(::perf_event_attr, sample_type));
static_assert(offsetof(perf::detail::EventAttributes, read_format) == offsetof(::perf_event_attr, read_format));
static_assert(offsetof(perf::detail::EventAttributes, wakeup_events) == offsetof(::perf_event_attr, wakeup_events));
static_assert(offsetof(perf::detail::EventAttributes, breakpoint_type) == offsetof(::perf_event_attr, bp_type));
static_assert(offsetof(perf::detail::EventAttributes, config1) == offsetof(::perf_event_attr, config1));

// The attributes of the event of a tracepoint hold its number and no sample.
inline constexpr perf::detail::EventAttributes kTracepointAttributes =
    perf::detail::tracepoint_attributes(perf::TracepointId{314});
static_assert(kTracepointAttributes.type == PERF_TYPE_TRACEPOINT && kTracepointAttributes.config == 314);
static_assert(kTracepointAttributes.sample_period == 0 && kTracepointAttributes.flags == 0);

CRUCIBLE_I_KNOW_WHAT_IM_DOING("ORACLE[kernel-header-library]: the kernel header and the C library are the models of the perf event door")
// The bytes of the attributes of the door are the first bytes of a kernel
// struct with the same fields.  The compare reads the bit-fields, so a wrong
// bit of inherit, of exclude_kernel or of exclude_hv fails it.
[[nodiscard]] bool attributes_match_the_kernel(perf::Event event, perf::SamplePeriod period,
                                               perf::Children children) noexcept {
    ::perf_event_attr kernel{};
    kernel.type = event.type.raw();
    kernel.size = PERF_ATTR_SIZE_VER0;
    kernel.config = event.config.raw();
    kernel.sample_period = period.raw();
    kernel.read_format = PERF_FORMAT_TOTAL_TIME_ENABLED | PERF_FORMAT_TOTAL_TIME_RUNNING;
    kernel.inherit = children == perf::Children::included ? 1 : 0;
    kernel.exclude_kernel = event.space == perf::EventSpace::user ? 1 : 0;
    kernel.exclude_hv = event.space == perf::EventSpace::user ? 1 : 0;
    perf::detail::EventAttributes const door = perf::detail::sample_attributes(event, period, children);
    return std::memcmp(&kernel, &door, PERF_ATTR_SIZE_VER0) == 0;
}

// True when the descriptor does not survive execve.
[[nodiscard]] bool closes_on_exec(perf::PerfEventRef<perf::perf_event_rights> handle) noexcept {
    int const descriptor_flags = ::fcntl(handle.abi_descriptor(), F_GETFD);
    return descriptor_flags >= 0 && (descriptor_flags & FD_CLOEXEC) != 0;
}
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

[[nodiscard]] int check_attributes() noexcept {
    constexpr perf::Children alone = perf::Children::excluded;
    constexpr perf::Children with_children = perf::Children::included;
    using Period = perf::SamplePeriod;
    if (!attributes_match_the_kernel(perf::hardware_event(perf::HardwareEvent::branch_misses), Period{10000}, alone)) {
        return 1;
    }
    if (!attributes_match_the_kernel(perf::software_event(perf::SoftwareEvent::major_page_faults), Period{1}, alone)) {
        return 2;
    }
    if (!attributes_match_the_kernel(perf::cache_read_miss(perf::Cache::last_level), Period{10000}, alone)) return 3;
    if (!attributes_match_the_kernel(perf::dynamic_event(perf::PmuType{11}), Period{100000}, alone)) return 4;
    if (!attributes_match_the_kernel(perf::software_event(perf::SoftwareEvent::cpu_migrations), Period{1}, alone)) {
        return 7;
    }
    if (!attributes_match_the_kernel(perf::hardware_event(perf::HardwareEvent::instructions), Period{0},
                                     with_children)) {
        return 5;
    }
    if (!attributes_match_the_kernel(perf::processor_event(perf::EventConfig{0xCA}), Period{0}, alone)) return 6;
    return 0;
}

// The first thread of a process has the id of the process.
[[nodiscard]] int check_identity() noexcept {
    IoBlockCtx ctx{eff::testing::test()};
    process::ProcessId const self = process::current_process(ctx);
    process::ThreadId const thread = process::current_thread(ctx);
    if (std::to_underlying(self) == 0) return 11;
    if (std::to_underlying(self) != std::to_underlying(thread)) return 12;
    return 0;
}

// True for an error that a host gives when its settings or its kernel refuse
// a perf event of an unprivileged process.
[[nodiscard]] bool is_refusal(Errno error) noexcept {
    return error == Errno::eacces || error == Errno::eperm || error == Errno::enoent || error == Errno::enosys
        || error == Errno::eopnotsupp;
}

// The software event of the major page faults of the own process.  An open
// descriptor does not survive execve.
[[nodiscard]] int check_open_or_refusal() noexcept {
    IoBlockCtx ctx{eff::testing::test()};
    perf::Event const faults = perf::software_event(perf::SoftwareEvent::major_page_faults);
    return perf::mint_perf_event(ctx, faults, perf::SamplePeriod{1}, process::current_process(ctx))
        .match(
            [](fixy::Linear<perf::PerfEventHandle> opened) -> int {
                perf::PerfEventHandle const handle = std::move(opened).consume();
                if (!handle.is_open()) return 21;
                if (!closes_on_exec(handle.ref())) return 22;
                return 0;
            },
            [](Errno error) -> int { return is_refusal(error) ? 0 : 23; });
}

// The steps of one counted loop.  Each step runs more than one user
// instruction, so the loop runs more instructions than this count.
constexpr std::uint64_t kCountedSteps = 10000000;

// The most runs of a counted loop whose count must reach kCountedSteps.  The
// counter of a virtual machine can lose the events of up to 160 ms with no
// sign (a lost count of utils/assay/core/meter.py), and a counter that the
// kernel shares counts a part of the time.  Each of the two only lowers a
// count.  So one count that reaches the steps proves the counter, and a wrong
// event or a lost inherit bit stays below the steps in each run.  One loop
// takes some milliseconds, so all runs together last longer than one loss.
constexpr std::uint32_t kCountRuns = 64;

// Runs the counted loop on the calling thread.
void run_counted_steps() noexcept {
    std::uint64_t volatile sum = 0;
    for (std::uint64_t step = 0; step < kCountedSteps; ++step) {
        sum = sum + step;
    }
}

// The count of counter at this moment, also when it had to wait for its turn.  The
// callers look for one large count, and a wait only lowers a count.
[[nodiscard]] foundation::core::Result<std::uint64_t, Errno>
count_so_far(perf::PerfEventRef<perf::perf_event_rights> counter) noexcept {
    IoBlockCtx const ctx{eff::testing::test()};
    return perf::read_timed_count(ctx, counter).map([](perf::TimedCount read) noexcept {
        return read.partial().count;
    });
}

// The counter of the instructions of the calling thread in user space.  A
// host whose perf_event_paranoid is 2 or less opens it with no privilege,
// unless it has no hardware PMU, as some virtual machines do.  A counted loop
// then raises the count by its steps or more, in one of kCountRuns runs.
[[nodiscard]] int check_instruction_counter() noexcept {
    IoBlockCtx ctx{eff::testing::test()};
    perf::Event const instructions = perf::hardware_event(perf::HardwareEvent::instructions);
    return perf::mint_perf_event(ctx, instructions, perf::SamplePeriod{0}, process::current_thread(ctx))
        .match(
            [](fixy::Linear<perf::PerfEventHandle> opened) -> int {
                perf::PerfEventHandle const handle = std::move(opened).consume();
                auto const counter = handle.ref();
                auto first = count_so_far(counter);
                if (first.is_err()) return 45;
                std::uint64_t before = std::move(first).expect("the read of the counter gave its count");
                for (std::uint32_t run = 0; run < kCountRuns; ++run) {
                    run_counted_steps();
                    auto read = count_so_far(counter);
                    if (read.is_err()) return 41;
                    std::uint64_t const after = std::move(read).expect("the read of the counter gave its count");
                    if (after < before) return 44;
                    if (after - before >= kCountedSteps) return 0;
                    before = after;
                }
                return 42;
            },
            [](Errno error) -> int { return is_refusal(error) ? 0 : 43; });
}

// Opens a counter of the user instructions of the calling thread with
// children, runs the counted loop on one child thread, joins it, and gives the
// count.  The parent only starts and joins the child, and in each build that
// runs far fewer instructions than kCountedSteps.  The error is the error of
// the open.  A start or a read that fails ends the process.
[[nodiscard]] foundation::core::Result<std::uint64_t, Errno> count_across_a_child(perf::Children children) noexcept {
    using Count = foundation::core::Result<std::uint64_t, Errno>;
    ThreadCtx const ctx{eff::testing::bg()};
    perf::Event const instructions = perf::hardware_event(perf::HardwareEvent::instructions);
    return perf::mint_perf_event(ctx, instructions, perf::SamplePeriod{0},
                                 perf::Task{process::current_thread(ctx), children})
        .match(
            [&ctx](fixy::Linear<perf::PerfEventHandle> opened) -> Count {
                perf::PerfEventHandle const counter = std::move(opened).consume();
                auto child = []() noexcept { run_counted_steps(); };
                fixy::thread::run_joined(ctx, fixy::thread::ThreadOptions{}, std::move(child))
                    .expect("the thread door starts the child thread");
                return count_so_far(counter.ref()).expect("the read of the counter gave its count");
            },
            [](Errno error) -> Count { return foundation::core::err(error); });
}

// The largest count of a counter with its children across one child, in runs
// that end when a count reaches kCountedSteps, kCountRuns runs at most.
[[nodiscard]] foundation::core::Result<std::uint64_t, Errno> largest_count_with_children() noexcept {
    std::uint64_t largest = 0;
    for (std::uint32_t run = 0; run < kCountRuns && largest < kCountedSteps; ++run) {
        CRUCIBLE_TRY(count, count_across_a_child(perf::Children::included));
        largest = fixy::max(largest, count);
    }
    return largest;
}

// A counter with its children counts the instructions of a thread that the
// task starts after the open.  A counter of the task alone does not.
[[nodiscard]] int check_children() noexcept {
    return largest_count_with_children().match(
        [](std::uint64_t with_children) -> int {
            if (with_children < kCountedSteps) return 62;
            return count_across_a_child(perf::Children::excluded)
                .match([](std::uint64_t alone) -> int { return alone < kCountedSteps ? 0 : 63; },
                       [](Errno error) -> int { return is_refusal(error) ? 0 : 61; });
        },
        [](Errno error) -> int { return is_refusal(error) ? 0 : 61; });
}

// A software event needs no counter of the processor, so no other event takes its
// turn, and its count is whole.
[[nodiscard]] int check_whole_count() noexcept {
    IoBlockCtx ctx{eff::testing::test()};
    perf::Event const faults = perf::software_event(perf::SoftwareEvent::major_page_faults);
    return perf::mint_perf_event(ctx, faults, perf::SamplePeriod{0}, process::current_thread(ctx))
        .match(
            [&ctx](fixy::Linear<perf::PerfEventHandle> opened) -> int {
                perf::PerfEventHandle const handle = std::move(opened).consume();
                run_counted_steps();
                auto const read = perf::read_timed_count(ctx, handle.ref()).expect("the read gives a count");
                if (read.partial().enabled == perf::EventTime{0}) return 81;
                return read.whole().is_some() ? 0 : 82;
            },
            [](Errno error) -> int { return is_refusal(error) ? 0 : 83; });
}

// The forced moves of the calling thread between two CPUs.
constexpr std::uint64_t kMoves = 20;

// Moves the calling thread to the CPU 0 and to the CPU 1 in turns.  False on a host
// that does not let it run on both.
[[nodiscard]] bool force_moves() noexcept {
    namespace ml = ::foundation::algebra::lattices;
    constexpr auto key = crucible::test::door_key_v<crucible::test::DoorCall::sched_setaffinity>;
    ::fixy::BgDrainCtx const ctx{::foundation::effects::testing::bg()};
    for (std::uint64_t move = 0; move < kMoves; move += 2) {
        if (::fixy::sched::mint_affinity<ml::AffinityMask::single(0)>(ctx, key).is_err()) return false;
        if (::fixy::sched::mint_affinity<ml::AffinityMask::single(1)>(ctx, key).is_err()) return false;
    }
    return true;
}

// The event of the CPU migrations of the calling thread counts each forced move.  The
// first move can find the thread on its CPU.  A process with no right to count the
// kernel gets the refusal of the kernel, and never an event that counts nothing.  This
// check leaves the thread on one CPU, so it runs last.
[[nodiscard]] int check_migrations() noexcept {
    IoBlockCtx ctx{eff::testing::test()};
    perf::Event const migrations = perf::software_event(perf::SoftwareEvent::cpu_migrations);
    return perf::mint_perf_event(ctx, migrations, perf::SamplePeriod{0}, process::current_thread(ctx))
        .match(
            [&ctx](fixy::Linear<perf::PerfEventHandle> opened) -> int {
                perf::PerfEventHandle const handle = std::move(opened).consume();
                if (!force_moves()) return 0;
                auto const read = perf::read_timed_count(ctx, handle.ref()).expect("the read gives a count");
                return read.whole().match([](std::uint64_t count) -> int { return count + 1 >= kMoves ? 0 : 101; },
                                          []() -> int { return 102; });
            },
            [](Errno error) -> int { return error == Errno::eacces || error == Errno::eperm ? 0 : 103; });
}

// The events of one thread that ask for a counter at the same time.  No PMU has
// as many counters for one event.
constexpr std::size_t kSharedEvents = 64;

// Some event of kSharedEvents waits for a counter, and its times tell it: the time
// with a counter is less than the enabled time.  No event has more time with a
// counter than it was enabled.
[[nodiscard]] int check_shared_count() noexcept {
    IoBlockCtx ctx{eff::testing::test()};
    perf::Event const misses = perf::hardware_event(perf::HardwareEvent::branch_misses);
    fixy::FixedArray<perf::PerfEventHandle, kSharedEvents> events{};
    for (fixy::Index<kSharedEvents> const index : fixy::IndexRange<kSharedEvents>{}) {
        Errno const refusal = perf::mint_perf_event(ctx, misses, perf::SamplePeriod{0}, process::current_thread(ctx))
                                  .match(
                                      [&events, index](fixy::Linear<perf::PerfEventHandle> opened) -> Errno {
                                          events.set(index, std::move(opened).consume());
                                          return Errno{};
                                      },
                                      [](Errno error) -> Errno { return error; });
        if (refusal != Errno{}) return is_refusal(refusal) ? 0 : 91;
    }
    run_counted_steps();
    std::size_t waiting = 0;
    for (perf::PerfEventHandle const& event : events) {
        auto const read = perf::read_timed_count(ctx, event.ref()).expect("the read gives a count");
        if (read.partial().running.raw() > read.partial().enabled.raw()) return 92;
        if (read.whole().is_none()) ++waiting;
    }
    return waiting != 0 ? 0 : 93;
}

// The three words of one read of the kernel: the count, the enabled time and the
// running time.
using CountWords = fixy::FixedArray<std::uint64_t, 3>;
constexpr CountWords kTornWords{7, 5, 9};
constexpr CountWords kWaitWords{7, 9, 5};
constexpr CountWords kWholeWords{8, 9, 9};

// The answer of the door to the words of some torn reads and of one last read.  A
// stream socket holds the words, and each read of the door takes the next three.
[[nodiscard]] foundation::core::Result<perf::TimedCount, Errno> read_after_torn(std::uint32_t torn,
                                                                                CountWords const& last) noexcept {
    using UnixStream = fixy::net::socket_kind::UnixStream;
    IoBlockCtx const ctx{eff::testing::test()};
    auto [first, second] = fixy::net::mint_socket_pair<UnixStream>(ctx).expect("the host makes a pair of sockets");
    auto const writer = std::move(first).consume();
    auto const reader = std::move(second).consume();
    for (std::uint32_t turn = 0; turn <= torn; ++turn) {
        auto const bytes = foundation::core::bit_cast<fixy::FixedArray<std::byte, sizeof(CountWords)>>(
            turn < torn ? kTornWords : last);
        CRUCIBLE_TEST_ASSERT(kTest, fixy::fs::write_full(ctx, writer.ref(), bytes.view()).is_ok());
    }
    CRUCIBLE_TRY(number, fixy::os::detail::HandleDoor::number_of(reader.ref()));
    return perf::detail::read_count_(fixy::mint_grant_key<fixy::atom::syscall::SyscallId::read>(ctx), number);
}

// The kernel can give a running time of a later moment than the enabled time (the torn
// read).  The door reads again until the times agree, and at most kMostCountReads
// times.  A wait for a counter is no torn read, so the first read gives it.
[[nodiscard]] int check_torn_reads() noexcept {
    constexpr std::uint32_t kMost = perf::kMostCountReads;
    auto const whole_after = [](std::uint32_t torn) noexcept {
        return read_after_torn(torn, kWholeWords).ok().and_then([](perf::TimedCount read) noexcept {
            return read.whole();
        });
    };
    if (whole_after(0) != fixy::some(std::uint64_t{8})) return 111;
    if (whole_after(1) != fixy::some(std::uint64_t{8})) return 112;
    if (whole_after(kMost - 1) != fixy::some(std::uint64_t{8})) return 113;
    if (read_after_torn(kMost, kWholeWords).err().value_or(Errno{}) != Errno::eagain) return 114;
    return read_after_torn(0, kWaitWords)
        .match(
            [](perf::TimedCount read) -> int {
                bool const is_wait = read.whole().is_none() && read.partial().running == perf::EventTime{5};
                return is_wait ? 0 : 115;
            },
            [](Errno) -> int { return 116; });
}

// The borrow of an empty handle has no count.
[[nodiscard]] int check_read_of_a_closed_handle() noexcept {
    IoBlockCtx ctx{eff::testing::test()};
    perf::PerfEventHandle const closed{};
    return perf::read_timed_count(ctx, closed.ref()).err().value_or(Errno{}) == Errno::ebadf ? 0 : 51;
}

// No PMU of a host has the largest type, so each host refuses the event:
// enoent where perf_event_paranoid lets the process ask, and eacces or eperm
// where it does not.
[[nodiscard]] int check_refusal_of_an_unknown_type() noexcept {
    IoBlockCtx ctx{eff::testing::test()};
    perf::Event const unknown{.type = perf::PmuType{0x7FFFFFFFU}, .config = perf::EventConfig{0}};
    return perf::mint_perf_event(ctx, unknown, perf::SamplePeriod{1}, process::current_process(ctx))
        .match(
            [](fixy::Linear<perf::PerfEventHandle> opened) -> int {
                drop(std::move(opened));
                return 31;
            },
            [](Errno error) -> int {
                bool const is_expected =
                    error == Errno::enoent || error == Errno::eacces || error == Errno::eperm || error == Errno::enosys;
                return is_expected ? 0 : 32;
            });
}

// No tracepoint of a kernel has the largest number, so each host refuses the
// event: einval where the process can trace, and eacces or eperm where it
// cannot.
[[nodiscard]] int check_refusal_of_an_unknown_tracepoint() noexcept {
    IoBlockCtx ctx{eff::testing::test()};
    return perf::mint_tracepoint_event(ctx, perf::TracepointId{0x7FFFFFFFU})
        .match(
            [](fixy::Linear<perf::TracepointEventHandle> opened) -> int {
                perf::TracepointEventHandle const event = std::move(opened).consume();
                return 71;
            },
            [](Errno error) -> int {
                bool const is_expected =
                    error == Errno::einval || error == Errno::eacces || error == Errno::eperm || error == Errno::enosys;
                return is_expected ? 0 : 72;
            });
}

}  // namespace

int main() {
    int failed = check_attributes();
    if (failed == 0) failed = check_identity();
    if (failed == 0) failed = check_open_or_refusal();
    if (failed == 0) failed = check_instruction_counter();
    if (failed == 0) failed = check_children();
    if (failed == 0) failed = check_whole_count();
    if (failed == 0) failed = check_shared_count();
    if (failed == 0) failed = check_torn_reads();
    if (failed == 0) failed = check_read_of_a_closed_handle();
    if (failed == 0) failed = check_refusal_of_an_unknown_type();
    if (failed == 0) failed = check_refusal_of_an_unknown_tracepoint();
    if (failed == 0) failed = check_migrations();
    if (failed != 0) {
        fixy::report(fixy::Sink::Err, "test_os_perf_event: check {} failed\n", failed);
        return failed;
    }
    ::fixy::check::pass(kTest, "test_os_perf_event: passed\n");
    return 0;
}
