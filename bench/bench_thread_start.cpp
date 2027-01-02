// The cost of the start and of the end of some threads, in the parts that the thread door of
// fixy/os/ThreadTasks.h adds to the bare start of the kernel.
//
// Rows of a whole call, for 1, 2, 4, 8, 32 and 128 threads
//   Each row starts the threads, and joins them.  The body is empty.  Each row adds one part
//   to the row before it.
//   clone N       the clone of the kernel on a stack that is ready, with no C library.  The
//                 thread takes its CPU itself, and the caller waits on the word of its id.
//                 The change of the CPU goes through the door of the base here too: one
//                 system call and one count of an event.
//   ready own N   pthread_create on a stack that is ready.  The thread takes its CPU itself.
//   ready N       the same with the CPU in the attributes, so the C library starts the thread
//                 stopped, sets its CPU from the caller, and lets it go.
//   fresh N       the same with a stack of 8 MiB of the C library, as the thread door asks.
//   mapped N      the same, and the caller maps the memory of a signal stack for each thread
//                 with mmap and mprotect, and unmaps it after the join.
//   signals N     the same, and the thread reads, sets and puts back its signal stack.
//   named N       the same, and the thread sets its timer slack and its name.
//   door N        run_beside_each of the thread door with an empty continuation.
//   door begin N  the part of a call of the door up to the begin of its last body.
//   door end N    the part of the same call from that begin to the return.
//
// Rows of one system call, alone and beside 8 threads that spin on other cores
//   An unmap sends an interrupt to each core that runs a thread of the process, and a change of
//   the map takes the one lock of the map.
//
// Memory
//   Before the rows, the bench makes one call of the door with 128 threads two times, and it
//   prints what the process holds after each of them more than before the first one.
//
// Nodes
//   The bench starts one thread on each node of the host, two times in turns, and it prints on
//   which node the pages of 64 KiB of its frames lie.  The C library gives the stack of the
//   thread on one node to the next thread on the other node.  A claim has the cores of one
//   node, so the other node gives no line there.  Without a claim, the bench prints these lines
//   and no row.
//
// Cores
//   The caller runs on the core of slot 0, and the thread k on the core of the slot k modulo
//   the count of the other slots, plus 1.  So the rows of 32 and 128 threads put more than one
//   thread on a core.
//
// Command
//       python3 utils/bin/loop bench --cores 16 bench_thread_start

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/os/NumaPlacement.h>
#include <fixy/os/Sched.h>
#include <fixy/os/ThreadTasks.h>
#include <fixy/os/Topology.h>
#include <foundation/Platform.h>
#include <foundation/Quarantine.h>
#include <foundation/algebra/lattices/AffinityLattice.h>
#include <foundation/core/Atomic.h>
#include <foundation/effects/Ctx.h>

#include <cstddef>
#include <cstdint>

#include "bench_alloc_cells_process.h"
#include "bench_harness.h"

CRUCIBLE_I_KNOW_WHAT_IM_DOING("MEASURE[raw-thread-start]: the bare starts of the kernel and of the C library are the references of the thread door")
#include <linux/futex.h>
#include <pthread.h>
#include <sched.h>
#include <signal.h>
#include <sys/mman.h>
#include <sys/prctl.h>
#include <sys/syscall.h>
#include <unistd.h>

namespace {

constexpr std::size_t kMostThreads = 128;
constexpr std::size_t kReadyStackBytes = std::size_t{256} << 10;
constexpr std::size_t kGuardBytes = std::size_t{4} << 10;
constexpr std::size_t kSignalStackBytes = std::size_t{64} << 10;

// The parts of a start.  Each one holds the parts before it, from ready on.
enum class Form : std::uint8_t {
    clone,
    ready_own,
    ready,
    fresh,
    mapped,
    signals,
    named,
};

// True for a form with the memory of a signal stack in a map of its own.
[[nodiscard]] constexpr bool has_own_map(Form form) noexcept { return form >= Form::mapped; }
[[nodiscard]] constexpr bool sets_signal_stack(Form form) noexcept { return form >= Form::signals; }

// What one thread of a raw form reads, and its handles.
struct Seat {
    // The CPU of the thread, for the attributes of the C library and for the door of the base.
    ::cpu_set_t cpus{};
    ::fixy::AffinityMask mask{};
    ::pthread_t handle{};
    char* ready_stack = nullptr;
    char* signal_memory = nullptr;
    int id = 0;
    Form form = Form::clone;
};

Seat seats[kMostThreads]{};

// The argument of the routine of a thread is the index of its seat.
void* argument_of(Seat const& seat) noexcept { return __builtin_bit_cast(void*, &seat - seats); }
Seat const& seat_of(void* argument) noexcept { return seats[__builtin_bit_cast(std::ptrdiff_t, argument)]; }

void end_on_error(bool is_error, char const* what) noexcept {
    if (!is_error) return;
    ::perror(what);
    ::abort();
}

// Maps the ready stacks one time, each with a guard below it, and touches the top pages.
void map_ready_stacks() noexcept {
    for (Seat& seat : seats) {
        void* const memory = ::mmap(nullptr, kGuardBytes + kReadyStackBytes, PROT_READ | PROT_WRITE,
                                    MAP_PRIVATE | MAP_ANONYMOUS | MAP_STACK, -1, 0);
        end_on_error(memory == MAP_FAILED, "mmap of a ready stack");
        seat.ready_stack = static_cast<char*>(memory) + kGuardBytes;
        end_on_error(::mprotect(memory, kGuardBytes, PROT_NONE) != 0, "mprotect of a guard");
        for (std::size_t byte = kReadyStackBytes / 2; byte < kReadyStackBytes; byte += 4096)
            seat.ready_stack[byte] = 1;
    }
}

void* map_signal_memory() noexcept {
    void* const memory =
        ::mmap(nullptr, kGuardBytes + kSignalStackBytes, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    end_on_error(memory == MAP_FAILED, "mmap of a signal stack");
    end_on_error(::mprotect(static_cast<char*>(memory) + kGuardBytes, kSignalStackBytes, PROT_READ | PROT_WRITE) != 0,
                 "mprotect of a signal stack");
    return memory;
}
void unmap_signal_memory(void* memory) noexcept {
    end_on_error(::munmap(memory, kGuardBytes + kSignalStackBytes) != 0, "munmap of a signal stack");
}

[[nodiscard]] constexpr ::fixy::InitLoadCtx grant_startup() noexcept {
    return ::fixy::InitLoadCtx{::foundation::effects::testing::init()};
}

// Gives the calling thread the CPUs of the mask, with one system call.
void take_cpus(::fixy::AffinityMask const& mask) noexcept {
    bool const is_taken =
        ::fixy::sched::change_affinity_to_mask(grant_startup(), bench::detail::affinity_set_key, mask).is_ok();
    bench::do_not_optimize(is_taken);
}

// The thread of the clone.  It shares the thread storage of the caller.  The door of its CPUs writes the
// pin event of the thread there, one word that no code of this bench reads.
int live_bare(void* argument) noexcept {
    take_cpus(seat_of(argument).mask);
    return 0;
}

void* live(void* argument) noexcept {
    Seat const& seat = seat_of(argument);
    if (seat.form == Form::ready_own) take_cpus(seat.mask);
    ::stack_t previous{};
    if (sets_signal_stack(seat.form)) {
        ::stack_t own{};
        own.ss_sp = seat.signal_memory + kGuardBytes;
        own.ss_size = kSignalStackBytes;
        static_cast<void>(::sigaltstack(nullptr, &previous));
        static_cast<void>(::sigaltstack(&own, &previous));
    }
    if (seat.form == Form::named) {
        static_cast<void>(::prctl(PR_SET_TIMERSLACK, 1UL));
        static_cast<void>(::prctl(PR_SET_NAME, "bench-start"));
    }
    if (sets_signal_stack(seat.form)) static_cast<void>(::sigaltstack(&previous, nullptr));
    return nullptr;
}

void start_clone(Seat& seat) noexcept {
    constexpr int kFlags = CLONE_VM | CLONE_FS | CLONE_FILES | CLONE_SIGHAND | CLONE_THREAD | CLONE_SYSVSEM
                         | CLONE_PARENT_SETTID | CLONE_CHILD_CLEARTID;
    end_on_error(
        ::clone(&live_bare, seat.ready_stack + kReadyStackBytes, kFlags, argument_of(seat), &seat.id, nullptr, &seat.id)
            < 0,
        "clone");
}
// The kernel clears the id and wakes the word when the thread has left its stack.
void join_clone(Seat& seat) noexcept {
    for (int id = __atomic_load_n(&seat.id, __ATOMIC_ACQUIRE); id != 0;
         id = __atomic_load_n(&seat.id, __ATOMIC_ACQUIRE))
        static_cast<void>(::syscall(SYS_futex, &seat.id, FUTEX_WAIT, id, nullptr, nullptr, 0));
}

void start_thread(Seat& seat) noexcept {
    ::pthread_attr_t attributes;
    end_on_error(::pthread_attr_init(&attributes) != 0, "pthread_attr_init");
    if (seat.form <= Form::ready) {
        end_on_error(::pthread_attr_setstack(&attributes, seat.ready_stack, kReadyStackBytes) != 0,
                     "pthread_attr_setstack");
    } else {
        end_on_error(::pthread_attr_setstacksize(&attributes, ::fixy::thread::default_stack_bytes) != 0,
                     "pthread_attr_setstacksize");
        end_on_error(::pthread_attr_setguardsize(&attributes, kGuardBytes) != 0, "pthread_attr_setguardsize");
    }
    if (seat.form != Form::ready_own)
        end_on_error(::pthread_attr_setaffinity_np(&attributes, sizeof(seat.cpus), &seat.cpus) != 0,
                     "pthread_attr_setaffinity_np");
    if (has_own_map(seat.form)) seat.signal_memory = static_cast<char*>(map_signal_memory());
    end_on_error(::pthread_create(&seat.handle, &attributes, &live, argument_of(seat)) != 0, "pthread_create");
    static_cast<void>(::pthread_attr_destroy(&attributes));
}
void join_thread(Seat& seat) noexcept {
    end_on_error(::pthread_join(seat.handle, nullptr) != 0, "pthread_join");
    if (has_own_map(seat.form)) unmap_signal_memory(seat.signal_memory);
}

// One call of a raw form: the starts in their order, and then the joins.
void run_raw(Form form, std::size_t threads) noexcept {
    for (std::size_t index = 0; index < threads; ++index) {
        seats[index].form = form;
        if (form == Form::clone)
            start_clone(seats[index]);
        else
            start_thread(seats[index]);
    }
    for (std::size_t index = 0; index < threads; ++index) {
        if (form == Form::clone)
            join_clone(seats[index]);
        else
            join_thread(seats[index]);
    }
}

void place_seat(std::size_t index, ::fixy::CpuIndex cpu) noexcept {
    seats[index].cpus = ::cpu_set_t{};
    CPU_SET(cpu.raw(), &seats[index].cpus);
    seats[index].mask = ::foundation::algebra::lattices::mask_of_cpu(cpu).expect("a CPU of a claim has a mask");
}

// One system call of a start, which the caller makes alone.
enum class Call : std::uint8_t {
    map_signal_stack,
    unmap_signal_stack,
    read_signal_stack,
    set_signal_stack,
    set_slack,
    set_name,
    read_policy,
    read_cpus,
    set_cpus,
};
constexpr std::size_t kCallsOfASample = 32;

void* mapped_memory[kCallsOfASample]{};
char own_signal_stack[kSignalStackBytes]{};

// Makes the call kCallsOfASample times.  The two calls on a map come in turn, so the first one
// fills mapped_memory and the second one empties it.
void make_calls(Call call) noexcept {
    ::stack_t own{};
    own.ss_sp = own_signal_stack;
    own.ss_size = kSignalStackBytes;
    ::stack_t previous{};
    ::cpu_set_t cpus{};
    ::fixy::AffinityMask const held_cpus =
        ::fixy::sched::read_affinity(grant_startup(), bench::detail::affinity_read_key).expect("a thread has CPUs");
    std::uint32_t attributes[14]{};
    for (void*& memory : mapped_memory) {
        switch (call) {
            case Call::map_signal_stack:
                memory = map_signal_memory();
                break;
            case Call::unmap_signal_stack:
                unmap_signal_memory(memory);
                break;
            case Call::read_signal_stack:
                static_cast<void>(::sigaltstack(nullptr, &previous));
                break;
            case Call::set_signal_stack:
                static_cast<void>(::sigaltstack(&own, &previous));
                break;
            case Call::set_slack:
                static_cast<void>(::prctl(PR_SET_TIMERSLACK, 1UL));
                break;
            case Call::set_name:
                static_cast<void>(::prctl(PR_SET_NAME, "bench-start"));
                break;
            case Call::read_policy:
                static_cast<void>(::syscall(SYS_sched_getattr, 0, attributes, sizeof(attributes), 0));
                break;
            case Call::read_cpus:
                static_cast<void>(::sched_getaffinity(0, sizeof(cpus), &cpus));
                break;
            case Call::set_cpus:
            default:
                take_cpus(held_cpus);
                break;
        }
    }
}

}  // namespace
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

namespace {

namespace eff = ::foundation::effects;
using StartCtx = eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Alloc>>;
[[nodiscard]] constexpr StartCtx grant_start() noexcept { return StartCtx{eff::testing::bg()}; }
constexpr std::size_t kSpinners = 8;
constexpr std::size_t kWarmup = 20;

using Reports = ::fixy::FixedList<bench::Report, 112>;

// The samples of a row of some threads, so each row takes less than about two seconds.
template <std::size_t Threads>
constexpr std::size_t kSamplesOf = Threads <= 8 ? 1000 : (Threads <= 32 ? 400 : 200);

template <std::size_t Samples, class Sample>
void add_row(Reports& reports, bench::RunName const& name, Sample const& sample) noexcept {
    for (std::size_t warm = 0; warm < kWarmup; ++warm)
        static_cast<void>(sample());
    ::fixy::HeapArray<double> times =
        ::fixy::mint_heap_array_with<double>(eff::testing::test().alloc, ::fixy::HeapCount<double>::constant<Samples>(),
                                             [&sample](std::size_t) noexcept { return sample(); });
    bench::add_report(reports, bench::report_of_samples(name, ::fixy::ElementCount{1}, times));
}

// The CPU of the thread of an index (the cores).
[[nodiscard]] ::fixy::CpuIndex cpu_of_thread(bench::Spread const& spread, std::size_t index) noexcept {
    std::uint32_t const slot =
        ::fixy::narrow<std::uint32_t>(index % (spread.count() - 1) + 1).expect("a slot is small");
    return spread.of_slot(bench::ThreadSlot{slot}).expect("the slot is in the claim");
}

[[nodiscard]] ::fixy::thread::ThreadOptions options_of(bench::Spread const& spread) noexcept {
    ::fixy::AffinityMask cpus{};
    for (std::size_t index = 0; index + 1 < spread.count(); ++index)
        cpus = ::fixy::AffinityLattice::join(
            cpus,
            ::foundation::algebra::lattices::mask_of_cpu(cpu_of_thread(spread, index)).expect("a CPU has a mask"));
    return ::fixy::thread::ThreadOptions{.affinity = cpus, .placement = ::fixy::thread::ThreadPlacement::OneCpuEach};
}

// The times of one call of the door in nanoseconds: up to the begin of its last body, and from
// there to the return.
struct DoorTimes {
    double to_last_begin = 0;
    double to_return = 0;
};

template <std::size_t Threads>
[[nodiscard]] DoorTimes time_door(::fixy::thread::ThreadOptions const& options) noexcept {
    ::fixy::Atomic<std::uint64_t> last_begin{0};
    std::uint64_t const began = bench::detail::read_monotonic_ns();
    ::fixy::thread::run_beside_each(
        grant_start(), options, ::fixy::thread::BesideCount<Threads>::check(Threads).expect("the count of the row"),
        [&last_begin](::fixy::thread::BesideIndex) noexcept {
            static_cast<void>(last_begin.fetch_max_acq_rel(bench::detail::read_monotonic_ns()));
        },
        []() noexcept {})
        .expect("the bench starts each thread");
    std::uint64_t const ended = bench::detail::read_monotonic_ns();
    std::uint64_t const begin = last_begin.load_acquire();
    return DoorTimes{static_cast<double>(begin - began), static_cast<double>(ended - begin)};
}

[[nodiscard]] ::fixy::TextView name_of(Form form) noexcept {
    switch (form) {
        case Form::clone:
            return "clone";
        case Form::ready_own:
            return "ready own";
        case Form::ready:
            return "ready";
        case Form::fresh:
            return "fresh";
        case Form::mapped:
            return "mapped";
        case Form::signals:
            return "signals";
        case Form::named:
        default:
            return "named";
    }
}

template <std::size_t Threads>
void add_start_rows(Reports& reports, ::fixy::thread::ThreadOptions const& options) noexcept {
    constexpr std::size_t samples = kSamplesOf<Threads>;
    for (Form const form : ::fixy::FixedArray<Form, 7>{Form::clone, Form::ready_own, Form::ready, Form::fresh,
                                                       Form::mapped, Form::signals, Form::named}) {
        add_row<samples>(reports, bench::format_name("{} {}", name_of(form), Threads), [form]() noexcept {
            std::uint64_t const began = bench::detail::read_monotonic_ns();
            run_raw(form, Threads);
            return static_cast<double>(bench::detail::read_monotonic_ns() - began);
        });
    }
    add_row<samples>(reports, bench::format_name("door {}", Threads), [&options]() noexcept {
        DoorTimes const times = time_door<Threads>(options);
        return times.to_last_begin + times.to_return;
    });
    add_row<samples>(reports, bench::format_name("door begin {}", Threads),
                     [&options]() noexcept { return time_door<Threads>(options).to_last_begin; });
    add_row<samples>(reports, bench::format_name("door end {}", Threads),
                     [&options]() noexcept { return time_door<Threads>(options).to_return; });
}

[[nodiscard]] ::fixy::TextView name_of(Call call) noexcept {
    switch (call) {
        case Call::map_signal_stack:
            return "map signal stack";
        case Call::unmap_signal_stack:
            return "unmap signal stack";
        case Call::read_signal_stack:
            return "read signal stack";
        case Call::set_signal_stack:
            return "set signal stack";
        case Call::set_slack:
            return "set slack";
        case Call::set_name:
            return "set name";
        case Call::read_policy:
            return "read policy";
        case Call::read_cpus:
            return "read CPUs";
        case Call::set_cpus:
        default:
            return "set CPUs";
    }
}

void add_call_rows(Reports& reports, std::size_t spinners) noexcept {
    for (Call const call : ::fixy::FixedArray<Call, 9>{
             Call::map_signal_stack, Call::unmap_signal_stack, Call::read_signal_stack, Call::set_signal_stack,
             Call::set_slack, Call::set_name, Call::read_policy, Call::read_cpus, Call::set_cpus}) {
        add_row<400>(reports, bench::format_name("{} beside {}", name_of(call), spinners), [call]() noexcept {
            if (call == Call::unmap_signal_stack) make_calls(Call::map_signal_stack);
            std::uint64_t const began = bench::detail::read_monotonic_ns();
            make_calls(call);
            std::uint64_t const ended = bench::detail::read_monotonic_ns();
            if (call == Call::map_signal_stack) make_calls(Call::unmap_signal_stack);
            return static_cast<double>(ended - began) / static_cast<double>(kCallsOfASample);
        });
    }
}

// What the process holds after a call of 128 threads more than before it (the memory).
void print_growth(::fixy::TextView when, alloc_cells::Reading const& before) noexcept {
    alloc_cells::Reading const after = alloc_cells::read_process();
    bench::print("  after the {} call of 128 threads: {} KiB resident, {} KiB of address space, {} mappings more\n",
                 when, ::fixy::saturating_sub(after.resident, before.resident) / 1024,
                 ::fixy::saturating_sub(after.mapped, before.mapped) / 1024,
                 ::fixy::saturating_sub(after.mappings, before.mappings));
}
void print_memory_of_calls(::fixy::thread::ThreadOptions const& options) noexcept {
    alloc_cells::Reading const before = alloc_cells::read_process();
    static_cast<void>(time_door<kMostThreads>(options));
    print_growth("first", before);
    static_cast<void>(time_door<kMostThreads>(options));
    print_growth("second", before);
}

// The pages of the frames of one thread on each node (the nodes).
void print_nodes() noexcept {
    ::fixy::InitLoadCtx const startup{eff::testing::init()};
    crucible::warden::TopologyRef const topology = bench::detail::harness_topology();
    ::fixy::AffinityMask const allowed = bench::cpus_of_bench_host(crucible::warden::allowed_cpus(startup));
    for (std::size_t round = 0; round < 2; ++round) {
        for (::fixy::NumaNodeId const node : (*topology).numa_node_ids()) {
            ::fixy::AffinityMask const cpus = ::fixy::topology::node_cpu_mask(*topology, node, allowed);
            ::fixy::thread::ThreadOptions const options{.affinity = cpus};
            if (options.affinity.is_empty()) continue;
            auto [census] =
                ::fixy::thread::run_joined(grant_start(), options, []() noexcept {
                    ::fixy::FixedArray<std::uint8_t, std::size_t{64} << 10U> frames{};
                    return ::fixy::numa::census_page_nodes(::fixy::InitLoadCtx{eff::testing::init()}, frames.view())
                        .expect("the kernel gives the node of each page");
                }).expect("the bench starts a thread on the node");
            bench::print("  a thread on node {}: {} of {} pages of its frames lie there\n", node.index().raw(),
                         census.pages_on(node), census.pages());
        }
    }
}

}  // namespace

int main() {
    bench::JsonTail const json = bench::env_json();
    bench::Spread const spread = bench::Spread::of_calling_thread();
    Reports reports{};
    if (spread.source() != bench::SpreadSource::Claim || spread.count() <= kSpinners) {
        print_nodes();
        bench::print("  no claim of nine cores: no row\n");
    } else {
        bench::pin_calling_thread_to(spread.of_slot(bench::ThreadSlot{0}).expect("a claim has slot 0"))
            .expect("the pin of the main thread to slot 0");
        map_ready_stacks();
        for (std::size_t index = 0; index < kMostThreads; ++index)
            place_seat(index, cpu_of_thread(spread, index));
        ::fixy::thread::ThreadOptions const options = options_of(spread);
        print_memory_of_calls(options);
        print_nodes();
        add_start_rows<1>(reports, options);
        add_start_rows<2>(reports, options);
        add_start_rows<4>(reports, options);
        add_start_rows<8>(reports, options);
        add_start_rows<32>(reports, options);
        add_start_rows<128>(reports, options);
        add_call_rows(reports, 0);
        ::fixy::Atomic<bool> has_ended{false};
        ::fixy::thread::run_beside_each(
            grant_start(), options, ::fixy::thread::BesideCount<kSpinners>::check(kSpinners).expect("the spinners"),
            [&has_ended](::fixy::thread::BesideIndex) noexcept {
                while (!has_ended.load_acquire())
                    CRUCIBLE_SPIN_PAUSE;
            },
            [&reports, &has_ended]() noexcept {
                add_call_rows(reports, kSpinners);
                has_ended.store_release(true);
            })
            .expect("the bench starts the spinners");
    }
    bench::emit_reports(reports.view(), json);
    return 0;
}
