// Each sense that watches a process counts the events of its own process, and it
// counts none of another process.
//
// A sense whose programs load, attach and count nothing looks like a sense of a
// quiet process.  So this test makes known events and reads the count of the
// kernel.  For each embedded object with the constant target_tgid other than the
// one of the hub, it loads and attaches the programs through the loader of the
// facades.  Then:
//   1. The process makes some events, and the count grows by at least as many.
//   2. A child makes as many events, and the count grows by the few events of the
//      wait of the process alone.
//
// The hub loads through its facade, one time in each of its two forms, and both
// hubs count the same events.  The kernel can skip a run of a program of the
// tracepoints while threads share a CPU.  So the test holds the range of a window,
// and not one number, to the count of the events that it made.  The scheduler
// counts and the CPU time compare with the ones that the kernel keeps.
//
// A busy host cannot disturb a bound.  Each event is a system call, a read or a
// switch of the process itself, so other work adds nothing to the count.  A sleep
// whose timer ends before the thread leaves its CPU makes no switch.  So the test
// sleeps until the kernel counted the voluntary switches of the thread.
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
#include <fixy/os/OwnedThread.h>
#include <fixy/os/Process.h>
#include <fixy/os/Sched.h>
#include <fixy/os/SignalTesting.h>
#include <fixy/os/Socket.h>
#include <fixy/os/ThreadTasks.h>
#include <fixy/os/Time.h>
#include <foundation/Quarantine.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/File.h>
#include <foundation/os/SignalDoor.h>

#include "bpf_embedded_objects.h"
#include "bpf_object_model.h"
#include "perf_capabilities.h"
#include "tcp_socket.h"

#include <netinet/in.h>
#include <sys/socket.h>

#include <cstddef>
#include <cstdint>
#include <utility>

namespace crucible::test {

// The tag of the mapping of a count.  The root of a tag takes a type with a name in
// each unit, so the tag stands outside the unnamed namespace.
struct WatchedCountTag final {};

}  // namespace crucible::test

namespace {

using crucible::perf::CountRange;
using crucible::perf::HubGroup;
using crucible::perf::HubWindow;
using crucible::perf::HubWindowStart;
using crucible::perf::Idx;
using crucible::perf::SenseHub;
using crucible::perf::SystemCallForm;
using crucible::test::WatchedCountTag;

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

// The startup context of a load of a facade.
constexpr ::fixy::InitLoadCtx kStartup{::foundation::effects::testing::init()};

namespace perf = crucible::perf::detail;

// The events that the test makes of each kind other than the switches.
constexpr std::uint64_t kEvents = 1000;

// The switches that the test makes.  Each one waits for a CPU of a busy host.
constexpr std::uint64_t kSwitches = 300;

// The most events of a process that waits for its child.  The start of the child and the
// wait are system calls and switches of the process itself, and the sense is right to
// count them: on Linux 7.2, 8 system calls, and 1 or 2 switches.
constexpr std::uint64_t kMostEventsOfAWait = 100;

// The events that a sense counts.
enum class Events : std::uint8_t {
    file_reads = 1,
    system_calls,
    futex_waits,
    voluntary_switches,
    // The samples of an event of the perf event door.  A program of this kind names
    // no event that the loader can attach it to, so this test makes no sample.
    // test_perf_pmu_sample_smoke moves its thread between two CPUs and counts the
    // samples of the moves.
    samples,
    // The open and the close of a listening TCP socket: two changes of the state of the
    // socket, which need no network.
    tcp_listeners,
    // Some closes of descriptors whose open the hub does not count, and the open and the
    // close of a socket, which it does count.
    lone_closes,
};

// The count of the events of make_events.
[[nodiscard]] constexpr std::uint64_t count_of_events(Events events) noexcept {
    return events == Events::voluntary_switches ? kSwitches : kEvents;
}

// Where the count of an object stands: the first word of map.
struct ObjectCount final {
    ::fixy::TextView function{};
    ::fixy::TextView map{};
    Events events = Events::system_calls;
};

// The function of the object of the hub, which has tests of its own.
constexpr ::fixy::TextView kHub = "sense_hub_bpf_object";

// The first word of a timeline is its write index.
constexpr ::fixy::FixedArray<ObjectCount, 7> kCounts{
    ObjectCount{.function = kHub, .map = "counters", .events = Events::file_reads},
    ObjectCount{.function = "syscall_latency_bpf_object", .map = "total_syscalls", .events = Events::system_calls},
    ObjectCount{.function = "syscall_tp_btf_bpf_object", .map = "total_syscalls", .events = Events::system_calls},
    ObjectCount{.function = "lock_contention_bpf_object", .map = "lock_wait_count", .events = Events::futex_waits},
    ObjectCount{.function = "sched_switch_bpf_object", .map = "sched_timeline", .events = Events::voluntary_switches},
    ObjectCount{.function = "sched_tp_btf_bpf_object", .map = "sched_timeline", .events = Events::voluntary_switches},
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

// The two calls that the socket door does not have.  Each one takes the numbers of open
// sockets, and gives 0 or a negative number for a call that failed.
CRUCIBLE_I_KNOW_WHAT_IM_DOING("ABI[tcp-socket-calls](downcast): the socket door has no listen and no connect, and these calls of C take an address as a sockaddr")
// Binds socket to a free port of the loopback, and listens on it.
[[nodiscard]] int listen_on_the_loopback(int socket) noexcept {
    ::sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = ::htonl(INADDR_LOOPBACK);
    int const bound = ::bind(socket, reinterpret_cast<::sockaddr*>(&address), sizeof(address));
    return bound == 0 ? ::listen(socket, 1) : bound;
}

// Connects socket to the address of listener.  size is the size of a sockaddr_in.
[[nodiscard]] int connect_to(int socket, int listener, ::socklen_t size) noexcept {
    ::sockaddr_in address{};
    int const named = ::getsockname(listener, reinterpret_cast<::sockaddr*>(&address), &size);
    return named == 0 ? ::connect(socket, reinterpret_cast<::sockaddr*>(&address), size) : named;
}
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

// A TCP socket that listens on the loopback.  A failed call ends the test.
[[nodiscard]] crucible::test::TcpSocket open_a_listener() noexcept {
    crucible::test::TcpSocket listener = crucible::test::open_tcp_socket(kTest);
    CRUCIBLE_TEST_ASSERT(kTest, listen_on_the_loopback(listener.ref().abi_descriptor()) == 0);
    return listener;
}

// Opens a listening socket on the loopback and a connection of this process to it, and
// calls read while both are open.  The kernel makes the socket of the other end of the
// connection at the handshake, before any accept.  Gives the value of read, or no value
// on a host whose loopback is down.
template <class Read>
[[nodiscard]] ::fixy::Option<std::uint64_t> read_with_a_connection(Read read) noexcept {
    crucible::test::TcpSocket const listener = open_a_listener();
    crucible::test::TcpSocket const client = crucible::test::open_tcp_socket(kTest);
    int const connected =
        connect_to(client.ref().abi_descriptor(), listener.ref().abi_descriptor(), sizeof(::sockaddr_in));
    if (connected != 0) return ::fixy::none;
    return ::fixy::some(std::uint64_t{read()});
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
        case Events::tcp_listeners: {
            // The end of the handle closes the socket.
            crucible::test::TcpSocket const listener = open_a_listener();
            return;
        }
        case Events::lone_closes: {
            // The set opens its roots with openat2.
            crucible::test::TcpSocket const counted = crucible::test::open_tcp_socket(kTest);
            ::foundation::os::RootSet const roots = ::fixy::fs::mint_root_set(kStartup, ::fixy::fs::RootPlan{});
            return;
        }
        case Events::samples:
        default:
            ::fixy::fatal("the test makes no sample");
    }
}

// Makes count_of_events events of the kind events.
void make_events(Events events) noexcept {
    if (events != Events::voluntary_switches) {
        for (std::uint64_t event = 0; event < kEvents; ++event)
            make_event(events);
        return;
    }
    std::uint64_t counted = read_voluntary_switches();
    std::uint64_t const wanted = counted + kSwitches;
    while (counted < wanted) {
        for (std::uint64_t event = counted; event < wanted; ++event)
            make_event(events);
        counted = read_voluntary_switches();
    }
}

// Runs work in a child, and waits for its end.
template <class Work>
void run_in_a_child(Work work) noexcept {
    auto child = ::fixy::process::spawn_child(kTest, work);
    ::fixy::process::ChildReport const report =
        ::fixy::process::wait(std::move(child).expect("the child starts")).expect("the child ends");
    CRUCIBLE_TEST_ASSERT(kTest, report.is_exit_with(0));
}

// The first word of mapped.
[[nodiscard]] std::uint64_t read_count(perf::ReadOnlyMapping<WatchedCountTag> const& mapped) noexcept {
    for (::fixy::mmap::SharedView<const std::uint64_t, 1> const words :
         mapped.template view_at<const std::uint64_t, 1>(0)) {
        return words.load_acquire(::fixy::index<0>());
    }
    ::fixy::fatal("the mapping holds the count");
}

// Loads the object of row, and holds its count to the events of this process and to the
// ones of a child.
void test_counts_its_process(ObjectCount const& row, perf::ObjectBytes bytes, perf::LoadFacts const& facts) noexcept {
    ::foundation::os::RootSet const roots = ::fixy::fs::mint_root_set(kStartup, ::fixy::fs::RootPlan{});
    perf::LoadSpec const spec{.facade = row.function, .bytecode = bytes, .attach_advice = "no program attached"};
    perf::BpfObject<64> object{};
    CRUCIBLE_TEST_ASSERT(kTest, object.load(kStartup, roots.ref(), facts, spec));
    CRUCIBLE_TEST_ASSERT(kTest, object.attach_failures().value() == 0);
    perf::ReadOnlyMapping<WatchedCountTag> const mapped =
        perf::map_array<WatchedCountTag>(kStartup, object, spec, row.map, ::fixy::ByteCount{sizeof(std::uint64_t)})
            .expect("the map of the count maps");

    std::uint64_t const made = count_of_events(row.events);
    std::uint64_t const before = read_count(mapped);
    make_events(row.events);
    std::uint64_t const own = read_count(mapped) - before;

    std::uint64_t const before_child = read_count(mapped);
    run_in_a_child([events = row.events]() noexcept { make_events(events); });
    std::uint64_t const of_the_child = read_count(mapped) - before_child;

    ::fixy::report(::fixy::Sink::Out, "  {}: {} of {} own events, and {} while a child made {}\n", row.function, own,
                   made, of_the_child, made);
    CRUCIBLE_TEST_ASSERT(kTest, own >= made);
    CRUCIBLE_TEST_ASSERT(kTest, of_the_child < kMostEventsOfAWait);
}

// The form of the programs for the system calls that a load of the hub gets on this kernel
// when it asks for many_functions.
[[nodiscard]] SystemCallForm form_of_this_kernel(perf::LoadFacts const& facts) noexcept {
    perf::ObjectModel const model = crucible::test::model_of("sense_hub", perf::sense_hub_bpf_object());
    return (*facts.kernel)
        .match(
            [&model](::fixy::btf::TargetRecords const& records) noexcept {
                return perf::attaches_many_functions(model, records) ? SystemCallForm::many_functions
                                                                     : SystemCallForm::tracepoints;
            },
            [](::fixy::btf::KernelRecordsError const&) noexcept { return SystemCallForm::tracepoints; });
}

// The hub of a load that asks for the form calls.  It has the form expected, and each of
// its programs counts.
[[nodiscard]] SenseHub load_hub(perf::LoadFacts const& facts, SystemCallForm calls, SystemCallForm expected) noexcept {
    ::foundation::os::RootSet const roots = ::fixy::fs::mint_root_set(kStartup, ::fixy::fs::RootPlan{});
    crucible::perf::LoadOptions const options{.reports = crucible::perf::LoadReports::none, .system_calls = calls};
    SenseHub hub = perf::load_sense_hub_against(kStartup, roots.ref(), facts, options).expect("the hub loads");
    CRUCIBLE_TEST_ASSERT(kTest, hub.system_call_form() == ::fixy::some(expected));
    CRUCIBLE_TEST_ASSERT(kTest, hub.attach_failures().value() == 0);
    ::fixy::report(::fixy::Sink::Out, "  a hub has {} programs\n", hub.attached_programs().value());
    return hub;
}

// The counter of hub.
[[nodiscard]] std::uint64_t read_counter(SenseHub const& hub, Idx counter) noexcept {
    return hub.read(
        ::foundation::effects::extract_bare_from_ctx<::foundation::effects::Effect::Nondet>(kTest))[counter];
}

// The runs of the programs of group that the kernel skipped, in a window or since the load.
[[nodiscard]] std::uint64_t skipped_of(crucible::perf::SkippedRuns const& skipped, HubGroup group) noexcept {
    return *skipped.get(std::to_underlying(group)).expect("each group has a place");
}

// One window of two hubs over the same events.  many is the hub of the load that asked for
// many_functions.
struct TwoWindows final {
    HubWindow tracepoints{};
    HubWindow many{};
};

// The windows of both hubs over a call of work.  The hub of many_functions reads a file at
// each end of its window, so its window holds the other one.
[[nodiscard]] TwoWindows count_over_call(SenseHub const& tracepoints, SenseHub const& many,
                                         ::fixy::CallRef<void() noexcept> const& work) noexcept {
    HubWindowStart const start_of_many = many.begin_window(kTest).expect("the window starts");
    HubWindowStart const start = tracepoints.begin_window(kTest).expect("the window starts");
    work();
    HubWindow const window = tracepoints.end_window(kTest, start).expect("the window ends");
    return TwoWindows{.tracepoints = window, .many = many.end_window(kTest, start_of_many).expect("the window ends")};
}

// The windows of both hubs over work, a body of any type.
template <class Work>
[[nodiscard]] TwoWindows count_over(SenseHub const& tracepoints, SenseHub const& many, Work work) noexcept {
    ::fixy::CallRef<void() noexcept> const call{work};
    return count_over_call(tracepoints, many, call);
}

// The events that the test made of one counter: at least low, and at most high.
struct Made final {
    Idx counter = crucible::perf::NUM_COUNTERS;
    std::uint64_t low = 0;
    std::uint64_t high = 0;
};

// Holds the range of made in both windows to the events of the test.  The range of the
// tracepoints can be wide.  The programs of many functions lose no call to a thread that
// shares its CPU, so their range has at most kMostEventsOfAWait more, for the loads and the
// map calls of other programs of the host.
void expect_made(::fixy::TextView name, TwoWindows const& windows, SystemCallForm form_of_many,
                 Made const& made) noexcept {
    CountRange const wide = windows.tracepoints.range_of(made.counter);
    CountRange const narrow = windows.many.range_of(made.counter);
    ::fixy::report(::fixy::Sink::Out, "  {}: made {} to {}, tracepoints {} to {}, many functions {} to {}\n", name,
                   made.low, made.high, wide.low, wide.high, narrow.low, narrow.high);
    CRUCIBLE_TEST_ASSERT(kTest, wide.low <= made.high && wide.high >= made.low);
    CRUCIBLE_TEST_ASSERT(kTest, narrow.low <= made.high && narrow.high >= made.low);
    if (form_of_many == SystemCallForm::many_functions)
        CRUCIBLE_TEST_ASSERT(kTest, narrow.high - narrow.low <= kMostEventsOfAWait);
}

// Both hubs count the calls of this thread, and none of a child.
void test_hubs_count_their_process(SenseHub const& tracepoints, SenseHub const& many, SystemCallForm form) noexcept {
    auto const make_calls = []() noexcept {
        make_events(Events::file_reads);
        make_events(Events::futex_waits);
    };
    TwoWindows const own = count_over(tracepoints, many, make_calls);
    // The window of the tracepoints ends with no read of a file inside of it.  The one of
    // many functions reads its file outside of the two reads of the counters.
    expect_made("own reads", own, form, Made{crucible::perf::IO_READ_OPS, kEvents, kEvents});
    expect_made("own waits", own, form, Made{crucible::perf::FUTEX_WAIT_COUNT, kEvents, kEvents});

    TwoWindows const of_child = count_over(tracepoints, many, [&make_calls]() noexcept { run_in_a_child(make_calls); });
    expect_made("reads of a child", of_child, form, Made{crucible::perf::IO_READ_OPS, 0, kMostEventsOfAWait});
    expect_made("waits of a child", of_child, form, Made{crucible::perf::FUTEX_WAIT_COUNT, 0, kMostEventsOfAWait});
    // The start of the child is a call of clone.
    expect_made("starts of a child", of_child, form, Made{crucible::perf::THREADS_CREATED, 1, 1});
}

// The sockets that the test holds open at one time.
constexpr std::uint64_t kSockets = 8;

// The gauge of the open sockets of both hubs follows each open and each close.  A skipped
// run leaves a gauge at most one off.
void test_hubs_follow_the_open_sockets(SenseHub const& tracepoints, SenseHub const& many,
                                       SystemCallForm form) noexcept {
    using Socket = ::fixy::net::SocketHandle<::fixy::net::socket_kind::UnixStream>;
    ::fixy::FixedList<Socket, kSockets> sockets{};
    TwoWindows const opened = count_over(tracepoints, many, [&sockets]() noexcept {
        for (std::uint64_t made = 0; made < kSockets; ++made) {
            Socket socket = ::fixy::net::mint_socket<::fixy::net::socket_kind::UnixStream>(kTest)
                                .expect("the process opens a socket")
                                .consume();
            CRUCIBLE_TEST_ASSERT(kTest, sockets.append(std::move(socket)).is_ok());
        }
    });
    expect_made("opened sockets", opened, form, Made{crucible::perf::FD_OPEN_OPS, kSockets, kSockets});
    TwoWindows const closed = count_over(tracepoints, many, [&sockets]() noexcept { sockets.clear(); });
    auto const compare = [](HubWindow const& open, HubWindow const& after) noexcept {
        std::uint64_t const skipped = skipped_of(after.skipped_since_load, HubGroup::descriptors);
        std::uint64_t const while_open = open.end[crucible::perf::NET_UNIX_ACTIVE];
        std::uint64_t const at_the_end = after.end[crucible::perf::NET_UNIX_ACTIVE];
        ::fixy::report(::fixy::Sink::Out, "  {} open sockets, and {} after the closes, with {} skipped runs\n",
                       while_open, at_the_end, skipped);
        CRUCIBLE_TEST_ASSERT(kTest, while_open + skipped >= kSockets && while_open <= kSockets + skipped);
        CRUCIBLE_TEST_ASSERT(kTest, at_the_end <= skipped);
    };
    compare(opened.tracepoints, closed.tracepoints);
    compare(opened.many, closed.many);
}

// The threads of a storm.
constexpr std::size_t kStormThreads = 8;

// The CPUs of the threads of a storm.
enum class StormCpus : std::uint8_t {
    // All threads share one CPU.  So the scheduler takes it from a thread at each place of
    // a call, also inside of a program that runs with preemption on.
    one = 1,
    // Each thread runs where the scheduler puts it.  So some programs write the same
    // counter at one time.
    each,
};

// Each of kStormThreads threads makes calls events of the kind events on cpus.
void make_storm(Events events, std::uint64_t calls, StormCpus cpus) noexcept {
    ::fixy::BgLoadCtx const background{::foundation::effects::testing::bg()};
    ::fixy::thread::ThreadOptions options{};
    if (cpus == StormCpus::one) {
        ::fixy::CpuIndex const cpu = ::fixy::sched::read_current_cpu(kTest).expect("the kernel gives the current CPU");
        options.affinity = ::foundation::algebra::lattices::mask_of_cpu(cpu).expect("the CPU has a mask");
    }
    ::fixy::FixedList<::fixy::thread::OwnedThread, kStormThreads> threads{};
    for (std::size_t made = 0; made < kStormThreads; ++made) {
        ::fixy::thread::OwnedThread thread =
            ::fixy::thread::mint_owned_thread(background, options, [events, calls]() noexcept {
                for (std::uint64_t call = 0; call < calls; ++call)
                    make_event(events);
            }).expect("the thread starts");
        CRUCIBLE_TEST_ASSERT(kTest, threads.append(std::move(thread)).is_ok());
    }
    // The end of the list joins each thread.
}

// Neither hub loses a call in silence when threads share a CPU.  The join of a thread can
// wait on a futex too.
void test_a_storm_loses_no_call_in_silence(SenseHub const& tracepoints, SenseHub const& many,
                                           SystemCallForm form) noexcept {
    constexpr std::uint64_t kCalls = 4000;
    constexpr std::uint64_t kMade = kStormThreads * kCalls;
    TwoWindows const windows =
        count_over(tracepoints, many, []() noexcept { make_storm(Events::futex_waits, kCalls, StormCpus::one); });
    expect_made("a storm of waits", windows, form,
                Made{crucible::perf::FUTEX_WAIT_COUNT, kMade, kMade + kMostEventsOfAWait});
    expect_made("threads of the storm", windows, form,
                Made{crucible::perf::THREADS_CREATED, kStormThreads, kStormThreads});
}

// The gate of the waiting threads, the counts of the threads that arrived at it and that
// left it, and the word that lets them end.  The body of a thread borrows nothing from the
// frame of its start.
constinit ::fixy::futex::FutexWord is_gate_open{0};
constinit ::fixy::futex::FutexWord waiters_arrived{0};
constinit ::fixy::futex::FutexWord waiters_left{0};
constinit ::fixy::futex::FutexWord may_waiters_end{0};

// Each wait counts when more threads wait at one time than the map of the starts holds,
// which is 1024.  The time of a wait with no start is unknown, and the window says so.
// The test runs one time in the process, because the gate opens one time.
void test_counts_more_waits_than_starts(SenseHub const& tracepoints, SenseHub const& many,
                                        SystemCallForm form) noexcept {
    constexpr std::uint32_t kWaiters = 1100;
    ::fixy::BgLoadCtx const background{::foundation::effects::testing::bg()};
    auto const sleep_until = [](::fixy::futex::FutexWord const& count) noexcept {
        while (count.load_acquire() != kWaiters)
            make_event(Events::voluntary_switches);
    };
    ::fixy::SegmentList<::fixy::thread::OwnedThread> threads{};
    for (std::uint32_t made = 0; made < kWaiters; ++made) {
        threads.append(kTest.cap().alloc,
                       ::fixy::thread::mint_owned_thread(background, ::fixy::thread::ThreadOptions{}, []() noexcept {
                           static_cast<void>(waiters_arrived.fetch_add_acq_rel(1));
                           do {
                               static_cast<void>(::fixy::futex::wait(kTest, is_gate_open, 0));
                           } while (is_gate_open.load_acquire() == 0);
                           static_cast<void>(waiters_left.fetch_add_acq_rel(1));
                           // The end of a thread can wait on a lock of the C library.
                           constexpr std::uint64_t kPause = 20000000;
                           while (may_waiters_end.load_acquire() == 0)
                               static_cast<void>(::fixy::time::mint_bounded_sleep<kPause>(kTest).sleep_for(kPause));
                       }).expect("the thread starts"));
    }
    sleep_until(waiters_arrived);
    // Time for the last threads to get from their arrival into the wait.
    make_events(Events::voluntary_switches);
    TwoWindows const windows = count_over(tracepoints, many, [&sleep_until]() noexcept {
        is_gate_open.store_release(1);
        CRUCIBLE_TEST_ASSERT(kTest, ::fixy::futex::wake_all(kTest, is_gate_open).is_ok());
        sleep_until(waiters_left);
    });
    may_waiters_end.store_release(1);
    // Each thread makes one call, and it ends inside of the window.
    expect_made("waits of many threads", windows, form, Made{crucible::perf::FUTEX_WAIT_COUNT, kWaiters, kWaiters});
    std::uint64_t const dropped = windows.many.growth[crucible::perf::FUTEX_DROPS];
    bool const is_time_known = windows.many.range_of(crucible::perf::FUTEX_WAIT_NS).is_exact();
    ::fixy::report(::fixy::Sink::Out, "  {} waits had no start\n", dropped);
    CRUCIBLE_TEST_ASSERT(kTest, dropped == 0 || !is_time_known);
}

// A gauge of both hubs is back at zero after a storm of the kind events.  One lost change
// leaves it wrong for ever, so each storm starts from the gauge that the earlier ones left.
void test_a_storm_keeps_a_gauge(SenseHub const& tracepoints, SenseHub const& many, Events events, std::uint64_t calls,
                                Idx gauge, HubGroup group) noexcept {
    for (StormCpus const cpus : ::fixy::FixedArray<StormCpus, 2>{StormCpus::each, StormCpus::one}) {
        TwoWindows const windows =
            count_over(tracepoints, many, [events, calls, cpus]() noexcept { make_storm(events, calls, cpus); });
        for (HubWindow const& window : ::fixy::FixedArray<HubWindow, 2>{windows.tracepoints, windows.many}) {
            std::uint64_t const skipped = skipped_of(window.skipped_since_load, group);
            ::fixy::report(::fixy::Sink::Out, "  the gauge {} is {} after a storm of {}, with {} skipped runs\n",
                           std::uint32_t{gauge}, window.end[gauge], kStormThreads * calls, skipped);
            CRUCIBLE_TEST_ASSERT(kTest, window.end[gauge] <= skipped);
        }
    }
}

// The socket of a new connection takes nothing from the gauge of the listening sockets.  The
// other gauges of TCP get no check here: the hub counts a change that fires on an idle CPU,
// and that change can belong to another process.
void test_a_connection_keeps_its_listener(SenseHub const& hub) noexcept {
    std::uint64_t const before = read_counter(hub, crucible::perf::NET_TCP_LISTEN);
    read_with_a_connection([&hub]() noexcept { return read_counter(hub, crucible::perf::NET_TCP_LISTEN); })
        .match(
            [before](std::uint64_t listening) noexcept {
                ::fixy::report(::fixy::Sink::Out, "  a connection to one listening socket leaves {}\n",
                               listening - before);
                CRUCIBLE_TEST_ASSERT(kTest, listening == before + 1);
            },
            []() noexcept {
                ::fixy::report(::fixy::Sink::Out, "  the loopback is down, so the test opens no connection\n");
            });
    CRUCIBLE_TEST_ASSERT(kTest, read_counter(hub, crucible::perf::NET_TCP_LISTEN) == before);
}

// The CPU time that this process used, in nanoseconds.  The read settles the time of the
// running thread first, so the scheduler program gets it before the read returns.
[[nodiscard]] std::uint64_t read_cpu_time() noexcept {
    auto const clock = ::fixy::time::mint_clock_reader<::fixy::ClockSource_v::ProcessCpu>(kTest);
    return clock.read(::foundation::effects::extract_bare_from_ctx<::foundation::effects::Effect::Nondet>(kTest))
        .expect("the host gives the CPU clock of a process")
        .peek();
}

// Computes until this process used nanoseconds more of CPU time.
void burn_cpu_time(std::uint64_t nanoseconds) noexcept {
    std::uint64_t const end = read_cpu_time() + nanoseconds;
    while (read_cpu_time() < end) {}
}

// Sends the signal user_one to a worker thread of this process.  The thread blocks the
// signal first and ends with it, so no action of the signal runs.
void signal_a_worker_thread() noexcept {
    namespace os = ::foundation::os;
    ::fixy::BgLoadCtx const bg{::foundation::effects::testing::bg()};
    CRUCIBLE_TEST_ASSERT(
        kTest, ::fixy::thread::run_joined(bg, ::fixy::thread::ThreadOptions{}, []() noexcept {
                   os::SignalKey const key = ::fixy::signal::mint_test_signal_key(kTest);
                   CRUCIBLE_TEST_ASSERT(kTest, os::change_signal_mask(key, os::SignalMaskChange::block,
                                                                      os::SignalMask::of(os::SignalNumber::user_one))
                                                   .is_ok());
                   CRUCIBLE_TEST_ASSERT(kTest,
                                        os::send_signal_to_calling_thread(key, os::SignalNumber::user_one).is_ok());
               }).is_ok());
}

// The counts of the hub agree with the ones that the kernel keeps for the thread and for
// the process.  A hub count can hold a few events more, because the reads of the kernel
// lie inside the reads of the hub.  The time of a child is no time of this process, and
// its switches and wakeups are none of this thread.  A signal to any thread of the process
// is a signal of the process.
void test_hub_counts_agree_with_the_kernel(SenseHub const& hub) noexcept {
    constexpr std::uint64_t kBurn = 100000000;
    signal_a_worker_thread();
    CRUCIBLE_TEST_ASSERT(kTest, read_counter(hub, crucible::perf::SIGNAL_LAST_SIGNO)
                                    == std::to_underlying(::foundation::os::SignalNumber::user_one));

    std::uint64_t const hub_switches = read_counter(hub, crucible::perf::SCHED_CTX_VOL);
    std::uint64_t const hub_wakeups = read_counter(hub, crucible::perf::WAKEUPS_RECEIVED);
    std::uint64_t const kernel_switches = read_voluntary_switches();
    make_events(Events::voluntary_switches);
    std::uint64_t const of_the_kernel = read_voluntary_switches() - kernel_switches;
    std::uint64_t const of_the_hub = read_counter(hub, crucible::perf::SCHED_CTX_VOL) - hub_switches;
    std::uint64_t const wakeups = read_counter(hub, crucible::perf::WAKEUPS_RECEIVED) - hub_wakeups;
    ::fixy::report(::fixy::Sink::Out, "  {} voluntary switches of the hub, {} of the kernel, {} wakeups\n", of_the_hub,
                   of_the_kernel, wakeups);
    CRUCIBLE_TEST_ASSERT(kTest, of_the_hub >= of_the_kernel && of_the_hub - of_the_kernel < kMostEventsOfAWait);
    CRUCIBLE_TEST_ASSERT(kTest, wakeups >= kSwitches);

    // The two counts of the CPU time of work differ by less than a hundredth of kBurn.  A
    // slow host adds the same time to both.
    auto const compare_cpu_time = [&hub](::fixy::TextView name, auto const& work) noexcept {
        static_cast<void>(read_cpu_time());
        std::uint64_t const hub_time = read_counter(hub, crucible::perf::SCHED_RUNTIME_NS);
        std::uint64_t const kernel_time = read_cpu_time();
        work();
        std::uint64_t const of_kernel = read_cpu_time() - kernel_time;
        std::uint64_t const of_hub = read_counter(hub, crucible::perf::SCHED_RUNTIME_NS) - hub_time;
        ::fixy::report(::fixy::Sink::Out, "  {}: {} ns of CPU time of the hub, {} of the kernel\n", name, of_hub,
                       of_kernel);
        std::uint64_t const difference = of_hub > of_kernel ? of_hub - of_kernel : of_kernel - of_hub;
        CRUCIBLE_TEST_ASSERT(kTest, difference < kBurn / 100);
    };
    compare_cpu_time("own work", []() noexcept { burn_cpu_time(kBurn); });
    compare_cpu_time("the wait for a child that works",
                     []() noexcept { run_in_a_child([]() noexcept { burn_cpu_time(kBurn); }); });
}

// Writes new_name and a zero in place of each old_name in bytes, and gives the count of
// them.  new_name is shorter, and a name in an object ends at its zero, so each other name
// stays in its place.  Complexity: linear in the bytes.
[[nodiscard]] std::size_t rename_in(::fixy::HeapArray<std::uint8_t>& bytes, ::fixy::TextView old_name,
                                    ::fixy::TextView new_name) noexcept {
    auto const has_old_name_at = [&bytes, old_name](std::size_t place) noexcept {
        for (char const character : old_name) {
            std::uint8_t const byte = *bytes.view().get(place).expect("the name fits before the end");
            if (byte != ::fixy::bit_cast<std::uint8_t>(character)) return false;
            ++place;
        }
        return true;
    };
    std::size_t found = 0;
    for (std::size_t place = 0; place + old_name.size() <= bytes.size(); ++place) {
        if (!has_old_name_at(place)) continue;
        std::size_t next = place;
        for (char const character : new_name)
            bytes.set(next++, ::fixy::bit_cast<std::uint8_t>(character));
        bytes.set(next, std::uint8_t{0});
        ++found;
    }
    return found;
}

// A copy of the object of the hub with two faults.  Its program for the exits names the
// function rcu_is_watching in place of the one of recvfrom.  The kernel has that function,
// and no probe can take it.  Its program sense_block_unplug names an event that no kernel
// has.
[[nodiscard]] ::fixy::HeapArray<std::uint8_t> object_with_two_faults() noexcept {
    ::fixy::HeapArray<std::uint8_t> bytes =
        ::fixy::mint_heap_array_copy<std::uint8_t>(kTest.cap().alloc, perf::sense_hub_bpf_object());
    CRUCIBLE_TEST_ASSERT(kTest, rename_in(bytes, "call_exits___x64_sys_recvfrom", "call_exits_rcu_is_watching") == 1);
    CRUCIBLE_TEST_ASSERT(kTest, rename_in(bytes, "tp_btf/block_unplug", "tp_btf/no_event") != 0);
    return bytes;
}

// A kernel that has the attach to many functions can still refuse it.  Then the load in
// that form is false, before the attach of any other program.  The load leaves out a
// program whose event the kernel lacks, and it gives the name of that program.
void test_a_refused_attach_ends_the_load(perf::LoadFacts const& facts) noexcept {
    ::fixy::HeapArray<std::uint8_t> const bytes = object_with_two_faults();
    ::foundation::os::RootSet const roots = ::fixy::fs::mint_root_set(kStartup, ::fixy::fs::RootPlan{});
    perf::LoadSpec const spec{.facade = "the refused function",
                              .bytecode = bytes.view(),
                              .attach_advice = "no program attached",
                              .reports = crucible::perf::LoadReports::none,
                              .calls = SystemCallForm::many_functions};
    perf::BpfObject<64> refused{};
    CRUCIBLE_TEST_ASSERT(kTest, !refused.load(kStartup, roots.ref(), facts, spec));
    CRUCIBLE_TEST_ASSERT(kTest, refused.attach_failures().value() == 1);
    CRUCIBLE_TEST_ASSERT(kTest, refused.attached().value() <= 1);
    std::size_t missing = 0;
    refused.visit_missing_programs([&missing](::fixy::TextView name) noexcept {
        CRUCIBLE_TEST_ASSERT(kTest, name == "sense_block_unplug");
        ++missing;
    });
    CRUCIBLE_TEST_ASSERT(kTest, missing == 1);
}

// The tests of the hub.  Each load and each end of a hub waits for the kernel, so all of
// them share one hub of each form.
void test_the_hub(perf::LoadFacts const& facts) noexcept {
    SystemCallForm const form = form_of_this_kernel(facts);
    CRUCIBLE_TEST_ASSERT(kTest, crucible::perf::LoadOptions{}.system_calls == SystemCallForm::tracepoints);
    SenseHub const tracepoints = load_hub(facts, SystemCallForm::tracepoints, SystemCallForm::tracepoints);
    SenseHub const many = load_hub(facts, SystemCallForm::many_functions, form);
    test_hubs_count_their_process(tracepoints, many, form);
    test_hubs_follow_the_open_sockets(tracepoints, many, form);
    test_hub_counts_agree_with_the_kernel(tracepoints);
    test_a_connection_keeps_its_listener(tracepoints);
    test_a_storm_loses_no_call_in_silence(tracepoints, many, form);
    test_counts_more_waits_than_starts(tracepoints, many, form);
    test_a_storm_keeps_a_gauge(tracepoints, many, Events::tcp_listeners, 1000, crucible::perf::NET_TCP_LISTEN,
                               HubGroup::tcp_states);
    test_a_storm_keeps_a_gauge(tracepoints, many, Events::lone_closes, 250, crucible::perf::FD_CURRENT,
                               HubGroup::descriptors);
    if (form == SystemCallForm::many_functions) test_a_refused_attach_ends_the_load(facts);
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
            if (row.events == Events::samples || function == kHub) return;
            test_counts_its_process(row, bytes, facts);
        });
        CRUCIBLE_TEST_ASSERT(kTest, watching == kCounts.size());
        test_the_hub(facts);
    });
    ::fixy::check::pass(kTest, "test_bpf_watched_process: all PASSED\n");
    return 0;
}
