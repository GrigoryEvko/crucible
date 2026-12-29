// Each sense that watches a process counts the events of its own process, and it
// counts none of another process.
//
// A sense whose programs load, attach and count nothing looks like a sense of a
// quiet process.  So this test makes known events and reads the count of the
// kernel.  For each embedded object with the constant target_tgid, it loads and
// attaches the programs through the loader of the facades.  Then:
//   1. The process makes kEvents events, and the count grows by at least kEvents.
//   2. A child makes kEvents events, and the count grows by the few events of the
//      wait of the process alone.
// A busy host cannot disturb either bound.  Each event is a system call, a read or
// a switch of the process itself, so other work adds nothing to the count.  A sleep
// whose timer ends before the thread leaves its CPU makes no switch.  So the test
// sleeps until the kernel counted kEvents voluntary switches of the thread.
//
// The walk reads the declarations of the objects, so the object of a new sense
// gets into the test with no line.  It ends the test until kCounts tells which map
// holds its count and which events it counts.
//
// The load needs CAP_BPF, CAP_PERFMON and CAP_DAC_READ_SEARCH.  A process without
// them ends with the exit code of a skip (skipped_test.h).

#include <crucible/perf/SenseHub.h>
#include <crucible/perf/detail/BpfHub.h>
#include <crucible/perf/detail/BpfObjects.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/Fs.h>
#include <fixy/os/Futex.h>
#include <fixy/os/Process.h>
#include <fixy/os/Time.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/File.h>

#include "bpf_embedded_objects.h"
#include "bpf_object_model.h"
#include "perf_capabilities.h"

#include <cstddef>
#include <cstdint>
#include <utility>

namespace crucible::test {

// The tag of the mapping of a count.  The root of a tag takes a type with a name in
// each unit, so the tag stands outside the unnamed namespace.
struct WatchedCountTag final {};

}  // namespace crucible::test

namespace {

using crucible::test::WatchedCountTag;

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

// The startup context of a load of a facade.
constexpr ::fixy::InitLoadCtx kStartup{::foundation::effects::testing::init()};

namespace perf = crucible::perf::detail;

// The events that the test makes, and the most events of a process that waits for
// its child.  The start of the child and the wait are system calls and switches of
// the process itself, and the sense is right to count them: on Linux 7.2, 8 system
// calls, and 1 or 2 switches.  An event of the child would add 1000.
constexpr std::uint64_t kEvents = 1000;
constexpr std::uint64_t kMostEventsOfAWait = kEvents / 10;

// The events that a sense counts.
enum class Events : std::uint8_t {
    file_reads = 1,
    system_calls,
    futex_waits,
    voluntary_switches,
    // The samples of an event of the perf event door.  No test proves this count:
    // the test makes no sample, because a program of this kind has no event of its
    // own that the loader can attach it to.
    samples,
};

// Where the count of an object stands: the word at the byte offset of map.
struct ObjectCount final {
    ::fixy::TextView function{};
    ::fixy::TextView map{};
    std::size_t offset = 0;
    Events events = Events::system_calls;
};

// The first word of a timeline is its write index.
constexpr ::fixy::FixedArray<ObjectCount, 7> kCounts{
    ObjectCount{.function = "sense_hub_bpf_object",
                .map = "counters",
                .offset = std::size_t{crucible::perf::IO_READ_OPS} * sizeof(std::uint64_t),
                .events = Events::file_reads},
    ObjectCount{.function = "syscall_latency_bpf_object", .map = "total_syscalls", .events = Events::system_calls},
    ObjectCount{.function = "syscall_tp_btf_bpf_object", .map = "total_syscalls", .events = Events::system_calls},
    ObjectCount{.function = "lock_contention_bpf_object", .map = "lock_wait_count", .events = Events::futex_waits},
    ObjectCount{.function = "sched_switch_bpf_object", .map = "sched_timeline", .events = Events::voluntary_switches},
    ObjectCount{.function = "sched_tp_btf_bpf_object", .map = "sched_timeline", .events = Events::voluntary_switches},
    // The row names the count, and nothing here proves it (Events::samples).
    ObjectCount{.function = "pmu_sample_bpf_object", .map = "pmu_sample_buf", .events = Events::samples},
};

// The row of the object of function.  An object with no row ends the test.
[[nodiscard]] ObjectCount count_of(::fixy::TextView function) noexcept {
    for (ObjectCount const& row : kCounts) {
        if (row.function == function) return row;
    }
    ::fixy::report(::fixy::Sink::Err, "{} watches a process and has no row in kCounts\n", function);
    ::fixy::fatal("each sense that watches a process has a row in kCounts");
}

// The voluntary switches of the calling thread, which the kernel counts.
[[nodiscard]] std::uint64_t read_voluntary_switches() noexcept {
    ::fixy::FixedText<8192> status{};
    auto const caps = kTest.cap();
    CRUCIBLE_TEST_ASSERT(kTest,
                         ::foundation::os::read_file(caps.io, caps.block, "/proc/thread-self/status", status).is_ok());
    return crucible::test::perf_capabilities_detail::value_of_line(status.view(), "voluntary_ctxt_switches:\t")
        .match(
            [](::fixy::TextView digits) noexcept {
                return ::fixy::parse<std::uint64_t>(digits).expect("the count is a number");
            },
            []() noexcept -> std::uint64_t { ::fixy::fatal("the status file holds the count"); });
}

// Makes one event of the kind events in the calling thread, or one sleep, which
// makes at most one switch.
void make_event(Events events) noexcept {
    switch (events) {
        case Events::file_reads: {
            ::fixy::FixedText<4096> text{};
            auto const caps = kTest.cap();
            CRUCIBLE_TEST_ASSERT(kTest,
                                 ::foundation::os::read_file(caps.io, caps.block, "/proc/self/stat", text).is_ok());
            return;
        }
        case Events::system_calls:
            static_cast<void>(::fixy::process::current_process(kTest));
            return;
        case Events::futex_waits: {
            // The word holds no 1, so the kernel ends the wait at once.
            ::fixy::futex::FutexWord const word{0};
            CRUCIBLE_TEST_ASSERT(kTest, ::fixy::futex::wait(kTest, word, 1).is_ok());
            return;
        }
        case Events::voluntary_switches:
            CRUCIBLE_TEST_ASSERT(kTest, ::fixy::time::mint_bounded_sleep<50000>(kTest).sleep_for(50000).is_ok());
            return;
        case Events::samples:
        default:
            ::fixy::fatal("the test makes no sample");
    }
}

// Makes kEvents events of the kind events.
void make_events(Events events) noexcept {
    if (events != Events::voluntary_switches) {
        for (std::uint64_t event = 0; event < kEvents; ++event)
            make_event(events);
        return;
    }
    std::uint64_t counted = read_voluntary_switches();
    std::uint64_t const wanted = counted + kEvents;
    while (counted < wanted) {
        for (std::uint64_t event = counted; event < wanted; ++event)
            make_event(events);
        counted = read_voluntary_switches();
    }
}

// The count at offset of mapped.
[[nodiscard]] std::uint64_t read_count(perf::ReadOnlyMapping<WatchedCountTag> const& mapped,
                                       std::size_t offset) noexcept {
    for (::fixy::mmap::SharedView<const std::uint64_t, 1> const words :
         mapped.template view_at<const std::uint64_t, 1>(offset)) {
        return words.load_acquire(::fixy::index<0>());
    }
    ::fixy::fatal("the mapping holds the count");
}

// Loads the object of row and holds its count to the events of this process and to
// the ones of a child.
void test_counts_its_process(ObjectCount const& row, perf::ObjectBytes bytes, perf::LoadFacts const& facts) noexcept {
    ::foundation::os::RootSet const roots = ::fixy::fs::mint_root_set(kStartup, ::fixy::fs::RootPlan{});
    perf::LoadSpec const spec{.facade = row.function, .bytecode = bytes, .attach_advice = "no program attached"};
    perf::BpfObject<64> object{};
    CRUCIBLE_TEST_ASSERT(kTest, object.load(kStartup, roots.ref(), facts, spec));
    CRUCIBLE_TEST_ASSERT(kTest, object.attach_failures().value() == 0);
    perf::ReadOnlyMapping<WatchedCountTag> const mapped =
        perf::map_array<WatchedCountTag>(kStartup, object, spec, row.map,
                                         ::fixy::ByteCount{row.offset + sizeof(std::uint64_t)})
            .expect("the map of the count maps");

    std::uint64_t const before = read_count(mapped, row.offset);
    make_events(row.events);
    std::uint64_t const own = read_count(mapped, row.offset) - before;

    std::uint64_t const before_child = read_count(mapped, row.offset);
    auto child = ::fixy::process::spawn_child(kTest, [events = row.events]() noexcept { make_events(events); });
    ::fixy::process::ChildReport const report =
        ::fixy::process::wait(std::move(child).expect("the child starts")).expect("the child ends");
    std::uint64_t const of_the_child = read_count(mapped, row.offset) - before_child;

    ::fixy::report(::fixy::Sink::Out, "  {}: {} of {} own events, and {} while a child made {}\n", row.function, own,
                   kEvents, of_the_child, kEvents);
    CRUCIBLE_TEST_ASSERT(kTest, report.is_exit_with(0));
    CRUCIBLE_TEST_ASSERT(kTest, own >= kEvents);
    CRUCIBLE_TEST_ASSERT(kTest, of_the_child < kMostEventsOfAWait);
}

}  // namespace

int main() {
    ::fixy::report(::fixy::Sink::Out, "test_bpf_watched_process:\n");
    if (!crucible::test::can_load_bpf()) {
        ::fixy::report(::fixy::Sink::Out, "[skipped] the process lacks the rights of the load\n");
        return crucible::test::kSkippedExit;
    }
    perf::with_load_facts(kStartup, [](perf::LoadFacts const& facts) noexcept {
        std::size_t watching = 0;
        crucible::test::for_each_embedded_object([&](::fixy::TextView function, perf::ObjectBytes bytes) noexcept {
            if (crucible::test::model_of(function, bytes).watched_process.is_none()) return;
            ObjectCount const row = count_of(function);
            ++watching;
            if (row.events == Events::samples) return;
            test_counts_its_process(row, bytes, facts);
        });
        CRUCIBLE_TEST_ASSERT(kTest, watching == kCounts.size());
    });
    ::fixy::check::pass(kTest, "test_bpf_watched_process: all PASSED\n");
    return 0;
}
