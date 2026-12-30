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
// The hub loads through its facade, one time in each of its forms that the kernel
// has, and each hub counts the same events.  The kernel can skip a run of a program
// while threads share a CPU.  So the test holds the range of a window, and not one
// number, to the count of the events that it made.  The scheduler counts and the
// CPU time compare with the ones that the kernel keeps.  test_bpf_hub_calls counts
// one call of each number.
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
#include "counted_faults.h"
#include "perf_capabilities.h"
#include "sense_hub_rig.h"
#include "tcp_socket.h"

#include <cerrno>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <sys/ioctl.h>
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
using crucible::perf::Idx;
using crucible::perf::SenseHub;
using crucible::perf::SystemCallForm;
using crucible::test::count_over;
using crucible::test::expect_made;
using crucible::test::has_form;
using crucible::test::kMostEventsOfAWait;
using crucible::test::kStartup;
using crucible::test::kTest;
using crucible::test::load_hub;
using crucible::test::Made;
using crucible::test::skipped_of;
using crucible::test::WatchedCountTag;

namespace perf = crucible::perf::detail;

// The events that the test makes of each kind other than the switches.
constexpr std::uint64_t kEvents = 1000;

// The switches that the test makes.  Each one waits for a CPU of a busy host.
constexpr std::uint64_t kSwitches = 300;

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
    // The opens and the closes of some descriptors: a socket, and the roots of a set.
    descriptors,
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

// The option of a socket whose calls do not wait, the one of a socket that shares its port, and
// the milliseconds after which the kernel gives up a connection at the next timer.
constexpr int kWaitsForNothing = 1;
constexpr int kSharesItsPort = 1;
constexpr int kFirstTimer = 1;

// The calls that the socket door does not have.  Each one takes the numbers of open sockets.
// The ones that give an int give 0, or a negative number for a call that failed.
CRUCIBLE_I_KNOW_WHAT_IM_DOING("ABI[tcp-socket-calls](downcast): the socket door has no listen and no connect, and these calls of C take an address as a sockaddr")
// Binds socket to a free port of the loopback.
[[nodiscard]] int bind_to_the_loopback(int socket) noexcept {
    ::sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = ::htonl(INADDR_LOOPBACK);
    return ::bind(socket, reinterpret_cast<::sockaddr*>(&address), sizeof(address));
}

// Connects socket to the address of listener.  size is the size of a sockaddr_in.
[[nodiscard]] int connect_to(int socket, int listener, ::socklen_t size) noexcept {
    ::sockaddr_in address{};
    int const named = ::getsockname(listener, reinterpret_cast<::sockaddr*>(&address), &size);
    return named == 0 ? ::connect(socket, reinterpret_cast<::sockaddr*>(&address), size) : named;
}

// Lets socket share its port with other sockets of this user.
[[nodiscard]] int share_the_port(int socket) noexcept {
    return ::setsockopt(socket, SOL_SOCKET, SO_REUSEPORT, &kSharesItsPort, sizeof kSharesItsPort);
}

// Binds socket to the address of first.  size is the size of a sockaddr_in.
[[nodiscard]] int bind_beside(int socket, int first, ::socklen_t size) noexcept {
    ::sockaddr_in address{};
    int const named = ::getsockname(first, reinterpret_cast<::sockaddr*>(&address), &size);
    return named == 0 ? ::bind(socket, reinterpret_cast<::sockaddr*>(&address), size) : named;
}

// Listens on socket, which has its address.
[[nodiscard]] int listen_on(int socket) noexcept { return ::listen(socket, 1); }

// Starts a connection of socket to the address of listener with no wait for the answer.  True
// when the kernel sent the first packet and got none back.
[[nodiscard]] bool start_a_connection(int socket, int listener) noexcept {
    return ::ioctl(socket, FIONBIO, &kWaitsForNothing) == 0 && connect_to(socket, listener, sizeof(::sockaddr_in)) == -1
        && errno == EINPROGRESS;
}

// Lets the kernel give up the connection of socket at its first timer, and waits for that.
[[nodiscard]] bool gives_up_at_the_first_timer(int socket) noexcept {
    return ::setsockopt(socket, IPPROTO_TCP, TCP_USER_TIMEOUT, &kFirstTimer, sizeof kFirstTimer) == 0;
}
[[nodiscard]] bool wait_for_the_refusal(int socket) noexcept {
    ::pollfd answer{.fd = socket, .events = POLLOUT, .revents = 0};
    return ::poll(&answer, 1, -1) == 1 && (answer.revents & POLLERR) != 0;
}
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

// A TCP socket that listens on the loopback.  A failed call ends the test.
[[nodiscard]] crucible::test::TcpSocket open_a_listener() noexcept {
    crucible::test::TcpSocket listener = crucible::test::open_tcp_socket(kTest);
    int const socket = listener.ref().abi_descriptor();
    CRUCIBLE_TEST_ASSERT(kTest, bind_to_the_loopback(socket) == 0 && listen_on(socket) == 0);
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
            ::fixy::futex::FutexWord word{0};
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
        case Events::descriptors: {
            // The set opens its roots with openat2.
            crucible::test::TcpSocket const socket = crucible::test::open_tcp_socket(kTest);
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

// The counter of hub.
[[nodiscard]] std::uint64_t read_counter(SenseHub const& hub, Idx counter) noexcept {
    return hub.read(
        ::foundation::effects::extract_bare_from_ctx<::foundation::effects::Effect::Nondet>(kTest))[counter];
}

// The hub counts the calls of this thread, and none of a child.
void test_a_hub_counts_its_process(SenseHub const& hub) noexcept {
    auto const make_calls = []() noexcept {
        make_events(Events::file_reads);
        make_events(Events::futex_waits);
    };
    HubWindow const own = count_over(hub, make_calls);
    expect_made("own reads", hub, own, Made{crucible::perf::IO_READ_OPS, kEvents, kEvents});
    expect_made("own waits", hub, own, Made{crucible::perf::FUTEX_WAIT_COUNT, kEvents, kEvents});

    HubWindow const of_child = count_over(hub, [&make_calls]() noexcept { run_in_a_child(make_calls); });
    expect_made("reads of a child", hub, of_child, Made{crucible::perf::IO_READ_OPS, 0, kMostEventsOfAWait});
    expect_made("waits of a child", hub, of_child, Made{crucible::perf::FUTEX_WAIT_COUNT, 0, kMostEventsOfAWait});
    // The start of the child is a call of clone.
    expect_made("starts of a child", hub, of_child, Made{crucible::perf::THREADS_CREATED, 1, 1});
}

// The sockets that the test holds open at one time.
constexpr std::uint64_t kSockets = 8;

// The gauge of the open sockets follows each open and each close.  A skipped run leaves a
// gauge at most one off.
void test_a_hub_follows_the_open_sockets(SenseHub const& hub) noexcept {
    using Socket = ::fixy::net::SocketHandle<::fixy::net::socket_kind::UnixStream>;
    ::fixy::FixedList<Socket, kSockets> sockets{};
    HubWindow const opened = count_over(hub, [&sockets]() noexcept {
        for (std::uint64_t made = 0; made < kSockets; ++made) {
            Socket socket = ::fixy::net::mint_socket<::fixy::net::socket_kind::UnixStream>(kTest)
                                .expect("the process opens a socket")
                                .consume();
            CRUCIBLE_TEST_ASSERT(kTest, sockets.append(std::move(socket)).is_ok());
        }
    });
    expect_made("opened sockets", hub, opened, Made{crucible::perf::FD_OPEN_OPS, kSockets, kSockets});
    HubWindow const closed = count_over(hub, [&sockets]() noexcept { sockets.clear(); });
    std::uint64_t const skipped = skipped_of(closed.skipped_since_load, HubGroup::descriptors);
    std::uint64_t const while_open = opened.end[crucible::perf::NET_UNIX_ACTIVE];
    std::uint64_t const at_the_end = closed.end[crucible::perf::NET_UNIX_ACTIVE];
    ::fixy::report(::fixy::Sink::Out, "  {} open sockets, and {} after the closes, with {} skipped runs\n", while_open,
                   at_the_end, skipped);
    CRUCIBLE_TEST_ASSERT(kTest, while_open + skipped >= kSockets && while_open <= kSockets + skipped);
    CRUCIBLE_TEST_ASSERT(kTest, at_the_end <= skipped);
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

// No hub loses a call in silence when threads share a CPU.  The join of a thread can wait
// on a futex too.  The waits hide no call of another group: no program of the hub serves
// two groups, other than the probed functions, which lose no call.
void test_a_storm_loses_no_call_in_silence(SenseHub const& hub) noexcept {
    constexpr std::uint64_t kCalls = 4000;
    constexpr std::uint64_t kMade = kStormThreads * kCalls;
    HubWindow const window =
        count_over(hub, []() noexcept { make_storm(Events::futex_waits, kCalls, StormCpus::one); });
    expect_made("a storm of waits", hub, window,
                Made{crucible::perf::FUTEX_WAIT_COUNT, kMade, kMade + kMostEventsOfAWait});
    expect_made("threads of the storm", hub, window,
                Made{crucible::perf::THREADS_CREATED, kStormThreads, kStormThreads});
    CountRange const threads = window.range_of(crucible::perf::THREADS_CREATED);
    CRUCIBLE_TEST_ASSERT(kTest, threads.high - threads.low <= kMostEventsOfAWait);
}

// A gauge is back at zero after a storm of the kind events.  One lost change leaves it wrong
// for ever, so each storm starts from the gauge that the earlier ones left.
void test_a_storm_keeps_a_gauge(SenseHub const& hub, Events events, std::uint64_t calls, Idx gauge,
                                HubGroup group) noexcept {
    for (StormCpus const cpus : ::fixy::FixedArray<StormCpus, 2>{StormCpus::each, StormCpus::one}) {
        HubWindow const window = count_over(hub, [events, calls, cpus]() noexcept { make_storm(events, calls, cpus); });
        std::uint64_t const skipped = skipped_of(window.skipped_since_load, group);
        ::fixy::report(::fixy::Sink::Out, "  the gauge {} is {} after a storm of {}, with {} skipped runs\n",
                       std::uint32_t{gauge}, window.end[gauge], kStormThreads * calls, skipped);
        CRUCIBLE_TEST_ASSERT(kTest, window.end[gauge] <= skipped);
    }
}

// The value of gauge, after a wait of some milliseconds until it is wanted.  A softirq thread
// can make the change of a socket after the call that caused it.
[[nodiscard]] std::uint64_t settle_gauge(SenseHub const& hub, Idx gauge, std::uint64_t wanted) noexcept {
    constexpr int kMostPauses = 1000;
    for (int pause = 0; pause < kMostPauses && read_counter(hub, gauge) != wanted; ++pause)
        make_event(Events::voluntary_switches);
    return read_counter(hub, gauge);
}

// The gauges of TCP hold the sockets of this process.  A connection to a listening socket of
// the process has two ends here, and the socket of its new end takes nothing from the
// listening one.  All of them are gone after the closes.
void test_the_gauges_hold_the_own_sockets(SenseHub const& hub) noexcept {
    std::uint64_t const listening = read_counter(hub, crucible::perf::NET_TCP_LISTEN);
    std::uint64_t const connected = read_counter(hub, crucible::perf::NET_TCP_ESTABLISHED);
    read_with_a_connection([&hub, connected]() noexcept {
        std::uint64_t const ends = settle_gauge(hub, crucible::perf::NET_TCP_ESTABLISHED, connected + 2);
        CRUCIBLE_TEST_ASSERT(kTest, ends == connected + 2);
        return read_counter(hub, crucible::perf::NET_TCP_LISTEN);
    })
        .match(
            [listening](std::uint64_t while_open) noexcept {
                ::fixy::report(::fixy::Sink::Out, "  a connection to one listening socket leaves {}\n",
                               while_open - listening);
                CRUCIBLE_TEST_ASSERT(kTest, while_open == listening + 1);
            },
            []() noexcept {
                ::fixy::report(::fixy::Sink::Out, "  the loopback is down, so the test opens no connection\n");
            });
    CRUCIBLE_TEST_ASSERT(kTest, read_counter(hub, crucible::perf::NET_TCP_LISTEN) == listening);
    CRUCIBLE_TEST_ASSERT(kTest, settle_gauge(hub, crucible::perf::NET_TCP_ESTABLISHED, connected) == connected);
}

// The sockets of another process move no gauge of this one, also when their changes fire on
// an idle CPU.  Both processes start connections that get no answer, because the listening
// socket has a full queue.  The kernel gives up the ones of the child at a timer, and this
// process keeps its own ones.
void test_a_neighbor_moves_no_gauge(SenseHub const& hub) noexcept {
    using crucible::test::TcpSocket;
    constexpr std::uint64_t kOwn = 4;
    constexpr std::uint64_t kOfTheChild = 8;
    TcpSocket const listener = open_a_listener();
    int const listening = listener.ref().abi_descriptor();
    // The queue of the listening socket takes two connections.
    ::fixy::FixedList<TcpSocket, 2 + kOwn> sockets{};
    for (int made = 0; made < 2; ++made) {
        TcpSocket socket = crucible::test::open_tcp_socket(kTest);
        if (connect_to(socket.ref().abi_descriptor(), listening, sizeof(::sockaddr_in)) != 0) {
            ::fixy::report(::fixy::Sink::Out, "  the loopback is down, so the test opens no connection\n");
            return;
        }
        CRUCIBLE_TEST_ASSERT(kTest, sockets.append(std::move(socket)).is_ok());
    }
    std::uint64_t const before = read_counter(hub, crucible::perf::NET_TCP_OTHER);
    for (std::uint64_t made = 0; made < kOwn; ++made) {
        TcpSocket socket = crucible::test::open_tcp_socket(kTest);
        CRUCIBLE_TEST_ASSERT(kTest, start_a_connection(socket.ref().abi_descriptor(), listening));
        CRUCIBLE_TEST_ASSERT(kTest, sockets.append(std::move(socket)).is_ok());
    }
    CRUCIBLE_TEST_ASSERT(kTest, read_counter(hub, crucible::perf::NET_TCP_OTHER) == before + kOwn);
    run_in_a_child([listening]() noexcept {
        ::fixy::FixedList<TcpSocket, kOfTheChild> own{};
        for (std::uint64_t made = 0; made < kOfTheChild; ++made) {
            TcpSocket socket = crucible::test::open_tcp_socket(kTest);
            CRUCIBLE_TEST_ASSERT(kTest, gives_up_at_the_first_timer(socket.ref().abi_descriptor())
                                            && start_a_connection(socket.ref().abi_descriptor(), listening));
            CRUCIBLE_TEST_ASSERT(kTest, own.append(std::move(socket)).is_ok());
        }
        for (TcpSocket const& socket : own)
            CRUCIBLE_TEST_ASSERT(kTest, wait_for_the_refusal(socket.ref().abi_descriptor()));
    });
    std::uint64_t const after = read_counter(hub, crucible::perf::NET_TCP_OTHER);
    ::fixy::report(::fixy::Sink::Out, "  {} starting connections stay while {} of a child end\n", after - before,
                   kOfTheChild);
    CRUCIBLE_TEST_ASSERT(kTest, after == before + kOwn);
    sockets.clear();
    CRUCIBLE_TEST_ASSERT(kTest, settle_gauge(hub, crucible::perf::NET_TCP_OTHER, before) == before);
}

// The threads that stand at the common start of a turn of test_threads_share_a_port.  A thread
// can live longer than the frame that starts it, so the count is no object of a frame.
constinit ::fixy::Atomic<std::uint32_t> at_the_start{0};

// The threads of a server listen on one port at one moment, each on a socket of its own.  The
// hub counts each of them.  So a connection to the last one still has both of its ends in the
// gauge, after all the other ones closed.  A turn finds a lost thread only when two of them
// listen at one time, so the test makes some turns.
void test_threads_share_a_port(SenseHub const& hub) noexcept {
    using crucible::test::TcpSocket;
    constexpr std::uint32_t kThreads = 4;
    constexpr int kTurns = 100;
    ::fixy::BgLoadCtx const background{::foundation::effects::testing::bg()};
    std::uint64_t const connected = read_counter(hub, crucible::perf::NET_TCP_ESTABLISHED);
    int lost = 0;
    for (int turn = 0; turn < kTurns; ++turn) {
        TcpSocket const last = crucible::test::open_tcp_socket(kTest);
        int const first = last.ref().abi_descriptor();
        CRUCIBLE_TEST_ASSERT(kTest, share_the_port(first) == 0 && bind_to_the_loopback(first) == 0);
        ::fixy::FixedList<TcpSocket, kThreads - 1> others{};
        for (std::uint32_t made = 1; made < kThreads; ++made) {
            TcpSocket other = crucible::test::open_tcp_socket(kTest);
            int const socket = other.ref().abi_descriptor();
            CRUCIBLE_TEST_ASSERT(kTest,
                                 share_the_port(socket) == 0 && bind_beside(socket, first, sizeof(::sockaddr_in)) == 0);
            CRUCIBLE_TEST_ASSERT(kTest, others.append(std::move(other)).is_ok());
        }
        at_the_start.store_release(0);
        auto const listen_at_the_start = [&background](int socket) noexcept {
            auto const body = [socket]() noexcept {
                static_cast<void>(at_the_start.fetch_add_acq_rel(1));
                while (at_the_start.load_acquire() < kThreads)
                    CRUCIBLE_SPIN_PAUSE;
                CRUCIBLE_TEST_ASSERT(kTest, listen_on(socket) == 0);
            };
            return ::fixy::thread::mint_owned_thread(background, ::fixy::thread::ThreadOptions{}, body)
                .expect("the thread starts");
        };
        {
            ::fixy::FixedList<::fixy::thread::OwnedThread, kThreads> threads{};
            CRUCIBLE_TEST_ASSERT(kTest, threads.append(listen_at_the_start(first)).is_ok());
            for (TcpSocket const& other : others)
                CRUCIBLE_TEST_ASSERT(kTest, threads.append(listen_at_the_start(other.ref().abi_descriptor())).is_ok());
        }
        others.clear();
        CRUCIBLE_TEST_ASSERT(kTest, settle_gauge(hub, crucible::perf::NET_TCP_ESTABLISHED, connected) == connected);
        TcpSocket const client = crucible::test::open_tcp_socket(kTest);
        if (connect_to(client.ref().abi_descriptor(), first, sizeof(::sockaddr_in)) != 0) {
            ::fixy::report(::fixy::Sink::Out, "  the loopback is down, so the test opens no connection\n");
            return;
        }
        std::uint64_t const ends = settle_gauge(hub, crucible::perf::NET_TCP_ESTABLISHED, connected + 2) - connected;
        CRUCIBLE_TEST_ASSERT(kTest, ends == 1 || ends == 2);
        lost += ends == 1 ? 1 : 0;
    }
    ::fixy::report(::fixy::Sink::Out, "  {} of {} turns lost a thread that listens beside others\n", lost, kTurns);
    CRUCIBLE_TEST_ASSERT(kTest, lost == 0);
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

// A window holds each page fault of the process, a minor one for a fresh page and a major one
// for a page that another thread gives.  An empty window has none of them.
void test_a_window_holds_the_page_faults(SenseHub const& hub) noexcept {
    using crucible::test::HandledPages;
    constexpr std::size_t kPages = 64;
    HandledPages const pages = HandledPages::make(kPages);
    CRUCIBLE_TEST_ASSERT(kTest, pages.is_ready());
    HubWindow const window = count_over(hub, [&pages]() noexcept {
        ::fixy::BgLoadCtx const background{::foundation::effects::testing::bg()};
        auto const give_each = [descriptor = pages.descriptor()]() noexcept {
            for (std::size_t given = 0; given < kPages; ++given)
                CRUCIBLE_TEST_ASSERT(kTest, HandledPages::give_a_page(descriptor));
        };
        ::fixy::thread::OwnedThread const giver =
            ::fixy::thread::mint_owned_thread(background, ::fixy::thread::ThreadOptions{}, give_each)
                .expect("the thread starts");
        pages.touch_each();
        CRUCIBLE_TEST_ASSERT(kTest, crucible::test::touch_fresh_pages(kPages));
    });
    HubWindow const empty = count_over(hub, []() noexcept {});
    pages.close();
    ::fixy::report(::fixy::Sink::Out, "  page faults: {} major and {} minor, and {} and {} in an empty window\n",
                   window.faults.major, window.faults.minor, empty.faults.major, empty.faults.minor);
    CRUCIBLE_TEST_ASSERT(kTest, window.faults.major >= kPages && window.faults.minor >= kPages);
    CRUCIBLE_TEST_ASSERT(kTest, empty.faults.major < kPages && empty.faults.minor < kPages);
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
    CRUCIBLE_TEST_ASSERT(kTest,
                         rename_in(bytes, "socket_exits___x64_sys_recvfrom", "socket_exits_rcu_is_watching") == 1);
    CRUCIBLE_TEST_ASSERT(kTest, rename_in(bytes, "tp_btf/block_unplug", "tp_btf/no_event") != 0);
    return bytes;
}

// A kernel that has the attach of form to many functions can still refuse it.  Then the load
// in that form is false, before the attach of any program of another event.  The load leaves
// out a program whose event the kernel lacks, and it gives the name of that program.
void test_a_refused_attach_ends_the_load(perf::LoadFacts const& facts, SystemCallForm form) noexcept {
    ::fixy::HeapArray<std::uint8_t> const bytes = object_with_two_faults();
    ::foundation::os::RootSet const roots = ::fixy::fs::mint_root_set(kStartup, ::fixy::fs::RootPlan{});
    perf::LoadSpec const spec{.facade = "the refused function",
                              .bytecode = bytes.view(),
                              .attach_advice = "no program attached",
                              .reports = crucible::perf::LoadReports::none,
                              .calls = form};
    perf::BpfObject<64> refused{};
    CRUCIBLE_TEST_ASSERT(kTest, !refused.load(kStartup, roots.ref(), facts, spec));
    CRUCIBLE_TEST_ASSERT(kTest, refused.attach_failures().value() == 1);
    // The most programs of many functions of one form are the eight of the traced functions.
    CRUCIBLE_TEST_ASSERT(kTest, refused.attached().value() < 8);
    std::size_t missing = 0;
    refused.visit_missing_programs([&missing](::fixy::TextView name) noexcept {
        CRUCIBLE_TEST_ASSERT(kTest, name == "sense_block_unplug");
        ++missing;
    });
    CRUCIBLE_TEST_ASSERT(kTest, missing == 1);
}

// The tests of the programs for the system calls, on one hub of form.  Each load and each
// end of a hub waits for the kernel, so all of them share the hub.
void test_the_hub_of(perf::LoadFacts const& facts, SystemCallForm form) noexcept {
    SenseHub const hub = load_hub(facts, form);
    test_a_hub_counts_its_process(hub);
    test_a_hub_follows_the_open_sockets(hub);
    test_a_storm_loses_no_call_in_silence(hub);
    test_a_storm_keeps_a_gauge(hub, Events::descriptors, 250, crucible::perf::FD_CURRENT, HubGroup::descriptors);
    // The programs of the other events are the same ones in each form.
    if (form != SystemCallForm::tracepoints) return;
    test_hub_counts_agree_with_the_kernel(hub);
    test_a_window_holds_the_page_faults(hub);
    test_the_gauges_hold_the_own_sockets(hub);
    test_a_neighbor_moves_no_gauge(hub);
    test_threads_share_a_port(hub);
    test_a_storm_keeps_a_gauge(hub, Events::tcp_listeners, 1000, crucible::perf::NET_TCP_LISTEN, HubGroup::tcp_states);
}

// The hub in each form that this kernel has.  A load that names no form gets the
// tracepoints.
void test_the_hub(perf::LoadFacts const& facts) noexcept {
    CRUCIBLE_TEST_ASSERT(kTest, crucible::perf::LoadOptions{}.system_calls == SystemCallForm::tracepoints);
    CRUCIBLE_TEST_ASSERT(kTest, crucible::perf::kQuietLoad.system_calls == SystemCallForm::tracepoints);
    test_the_hub_of(facts, SystemCallForm::tracepoints);
    for (SystemCallForm const form :
         ::fixy::FixedArray<SystemCallForm, 2>{SystemCallForm::traced_functions, SystemCallForm::probed_functions}) {
        if (!has_form(facts, form)) continue;
        test_the_hub_of(facts, form);
        test_a_refused_attach_ends_the_load(facts, form);
    }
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
