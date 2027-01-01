// The time of one call of a thread door whose bodies are empty: from the call to its return.
//
// Rows
//   fork K        mint_permission_fork of fixy/concurrent/PermissionFork.h with K children
//   joined K      run_joined of fixy/os/ThreadTasks.h with K bodies
//   beside K      run_beside_each of fixy/os/ThreadTasks.h with K threads and an empty
//                 continuation
//   kept fork K, kept joined K, kept beside K
//                 the same calls on the threads of an owner of fixy/os/ParkedThreads.h
//   first kept K  the first call of a new owner, which starts its threads, and the end of
//                 the owner is not in the time
//   end K         the end of an owner of K parked threads
//   one kept call K
//                 the mint of an owner, one call and its end, which is the worst use of an
//                 owner.  The row joined K at once does the same work with new threads
//
//   Each call row has three forms.  "at once" follows the call before it with no gap.  In
//   the other two, the caller rests before each call, for 200 microseconds and for 2
//   milliseconds.  A parked thread sleeps in the kernel then.  The kernel of a virtual
//   machine wakes a thread sooner after a short sleep than after a long one, so the two
//   rests differ.
//
// Cores
//   The caller runs on the core of slot 0, and the thread k of the rows with options on the
//   core of slot k + 1.  The fork with new threads takes no options.  On isolated cores, no
//   load balancer moves a thread, so its children stay on the core of the caller.
//
// Memory
//   With the arguments memory and new-4, kept-4, new-256 or kept-256, the program prints the
//   anonymous memory of its process behind one call of 8 bodies: right after the call, 2 s
//   later and at the end of the owner.  A body touches 4 or 256 KiB of its stack.  The kernel
//   stack of a thread is no part of these numbers.  They need no reserved core.
//
// Command
//       python3 utils/bin/loop bench --cores 9 bench_thread_fork

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/concurrent/PermissionFork.h>
#include <fixy/os/Args.h>
#include <fixy/os/FileLines.h>
#include <fixy/os/ParkedThreads.h>
#include <fixy/os/ThreadTasks.h>
#include <fixy/os/Time.h>
#include <foundation/Platform.h>
#include <foundation/algebra/lattices/AffinityLattice.h>
#include <foundation/core/Index.h>
#include <foundation/effects/Ctx.h>
#include <foundation/permissions/Permission.h>

#include <cstddef>
#include <cstdint>
#include <utility>

#include "bench_harness.h"

namespace {

namespace eff = ::foundation::effects;
namespace perm = ::foundation::permissions;

using ForkCtx = eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Alloc>>;
constexpr ForkCtx kCtx{eff::testing::bg()};

constexpr std::size_t kMostThreads = 8;
constexpr std::size_t kSamples = 1000;
constexpr std::size_t kWarmup = 50;
constexpr std::size_t kOwners = 200;

template <std::size_t Count, typename Order>
struct whole_of;
template <std::size_t Count>
using Whole = whole_of<Count, std::make_index_sequence<Count>>;

template <std::size_t Count, std::size_t Index>
struct Part {
    using permission_row = eff::Row<>;
    using permission_parent = Whole<Count>;
};

template <std::size_t Count, std::size_t... Is>
struct whole_of<Count, std::index_sequence<Is...>> {
    using permission_row = eff::Row<>;
    using permission_split = perm::split_into<Part<Count, Is>...>;
};

// The rest of the caller before a call, in nanoseconds.
enum class Rest : std::uint32_t {
    None = 0,
    Short = 200000,
    Long = 2000000,
};

[[nodiscard]] ::fixy::TextView text_of(Rest rest) noexcept {
    switch (rest) {
        case Rest::None:
            return "at once";
        case Rest::Short:
            return "after 200 us";
        case Rest::Long:
        default:
            return "after 2 ms";
    }
}

void take_rest(Rest rest) noexcept {
    std::uint64_t const time = static_cast<std::uint32_t>(rest);
    std::uint64_t const began = bench::detail::read_monotonic_ns();
    while (bench::detail::read_monotonic_ns() - began < time)
        CRUCIBLE_SPIN_PAUSE;
}

// The time of one call of step.
template <class Step>
[[nodiscard]] double time_of(Step const& step) noexcept {
    std::uint64_t const began = bench::detail::read_monotonic_ns();
    step();
    return static_cast<double>(bench::detail::read_monotonic_ns() - began);
}

template <class Call>
[[nodiscard]] bench::Report measure_calls(::fixy::TextView door, std::size_t threads, Rest rest,
                                          Call const& call) noexcept {
    for (std::size_t warm = 0; warm < kWarmup; ++warm) {
        take_rest(rest);
        call();
    }
    ::fixy::HeapArray<double> times = ::fixy::mint_heap_array_with<double>(
        eff::testing::test().alloc, ::fixy::HeapCount<double>::constant<kSamples>(),
        [&call, rest](std::size_t) noexcept {
            take_rest(rest);
            return time_of(call);
        });
    return bench::report_of_samples(bench::format_name("{} {} {}", door, threads, text_of(rest)),
                                    ::fixy::ElementCount{1}, times);
}

// The options of the threads: the thread k on the core of slot k + 1.
[[nodiscard]] ::fixy::thread::ThreadOptions options_of(bench::Spread const& spread, std::size_t threads) noexcept {
    ::fixy::AffinityMask cpus{};
    for (std::uint32_t slot = 1; slot <= threads; ++slot) {
        for (::fixy::CpuIndex const cpu : spread.of_slot(bench::ThreadSlot{slot}))
            cpus = ::fixy::AffinityLattice::join(
                cpus, ::foundation::algebra::lattices::mask_of_cpu(cpu).expect("a CPU of a claim has a mask"));
    }
    return ::fixy::thread::ThreadOptions{.affinity = cpus, .placement = ::fixy::thread::ThreadPlacement::OneCpuEach};
}

// The body of the child of an index, which does nothing.
template <std::size_t Index>
struct EmptyChild {
    template <typename View>
    void operator()(View const&, auto const&) const noexcept {}
};

template <std::size_t Count, typename... Threads, std::size_t... Is>
void call_fork(std::index_sequence<Is...> /*order*/, Threads&... threads) noexcept {
    auto forked = ::fixy::concurrent::mint_permission_fork<Part<Count, Is>...>(
        kCtx, threads..., perm::mint_permission_root<Whole<Count>>(), EmptyChild<Is>{}...);
    ::foundation::linear::drop(std::move(forked).expect("the bench starts each child"));
}

template <typename Threads, std::size_t... Is>
void call_joined(Threads& threads, std::index_sequence<Is...> /*order*/) noexcept {
    ::fixy::thread::run_joined(kCtx, threads, [index = Is]() noexcept { static_cast<void>(index); }...)
        .expect("the bench starts each body");
}

template <std::size_t Count, typename Threads>
void call_beside(Threads& threads) noexcept {
    ::fixy::thread::run_beside_each(
        kCtx, threads, ::fixy::thread::BesideCount<Count>::check(Count).expect("the count of the row"),
        [](::fixy::thread::BesideIndex) noexcept {}, []() noexcept {})
        .expect("the bench starts each thread");
}

using Reports = ::fixy::FixedList<bench::Report, 80>;

// The rows of the first call and of the end of an owner.
template <std::size_t Count>
void add_owner_rows(Reports& reports, ::fixy::thread::ThreadOptions const& options) noexcept {
    constexpr std::make_index_sequence<Count> order{};
    ::fixy::HeapArray<double> ends =
        ::fixy::mint_heap_array_with<double>(eff::testing::test().alloc, ::fixy::HeapCount<double>::constant<kOwners>(),
                                             [&options, order](std::size_t) noexcept {
                                                 std::uint64_t began = 0;
                                                 {
                                                     auto threads =
                                                         ::fixy::thread::mint_parked_threads<Count>(kCtx, options);
                                                     call_joined(threads, order);
                                                     take_rest(Rest::Short);
                                                     began = bench::detail::read_monotonic_ns();
                                                 }
                                                 return static_cast<double>(bench::detail::read_monotonic_ns() - began);
                                             });
    ::fixy::HeapArray<double> firsts = ::fixy::mint_heap_array_with<double>(
        eff::testing::test().alloc, ::fixy::HeapCount<double>::constant<kOwners>(),
        [&options, order](std::size_t) noexcept {
            auto threads = ::fixy::thread::mint_parked_threads<Count>(kCtx, options);
            return time_of([&threads, order]() noexcept { call_joined(threads, order); });
        });
    ::fixy::HeapArray<double> alone =
        ::fixy::mint_heap_array_with<double>(eff::testing::test().alloc, ::fixy::HeapCount<double>::constant<kOwners>(),
                                             [&options, order](std::size_t) noexcept {
                                                 return time_of([&options, order]() noexcept {
                                                     auto threads =
                                                         ::fixy::thread::mint_parked_threads<Count>(kCtx, options);
                                                     call_joined(threads, order);
                                                 });
                                             });
    bench::add_report(reports, bench::report_of_samples(bench::format_name("one kept call {}", Count),
                                                        ::fixy::ElementCount{1}, alone));
    bench::add_report(
        reports, bench::report_of_samples(bench::format_name("first kept {}", Count), ::fixy::ElementCount{1}, firsts));
    bench::add_report(reports,
                      bench::report_of_samples(bench::format_name("end {}", Count), ::fixy::ElementCount{1}, ends));
}

template <std::size_t Count>
void add_rows(Reports& reports, bench::Spread const& spread) noexcept {
    constexpr std::make_index_sequence<Count> order{};
    ::fixy::thread::ThreadOptions const options = options_of(spread, Count);
    auto kept = ::fixy::thread::mint_parked_threads<Count>(kCtx, options);
    for (Rest const rest : ::fixy::FixedArray<Rest, 3>{Rest::None, Rest::Short, Rest::Long}) {
        auto const add = [&reports, rest](::fixy::TextView door, auto const& call) noexcept {
            bench::add_report(reports, measure_calls(door, Count, rest, call));
        };
        add("fork", [order]() noexcept { call_fork<Count>(order); });
        add("kept fork", [&kept, order]() noexcept { call_fork<Count>(order, kept); });
        add("joined", [&options, order]() noexcept { call_joined(options, order); });
        add("kept joined", [&kept, order]() noexcept { call_joined(kept, order); });
        add("beside", [&options]() noexcept { call_beside<Count>(options); });
        add("kept beside", [&kept]() noexcept { call_beside<Count>(kept); });
    }
    add_owner_rows<Count>(reports, options);
}

// ── Memory ────────────────────────────────────────────────────

constexpr ::fixy::TestRunnerCtx kTest{eff::testing::test()};

// The anonymous memory of the process in KiB, and its mappings.
struct Held {
    std::uint64_t kibibytes = 0;
    std::uint64_t mappings = 0;
};

[[nodiscard]] Held read_held() noexcept {
    ::fixy::FixedText<2048> rollup{};
    ::foundation::os::read_file(kTest.cap().io, kTest.cap().block, "/proc/self/smaps_rollup", rollup)
        .expect("the bench reads its own memory");
    std::uint64_t mappings = 0;
    auto count_line = [&mappings](::fixy::TextView) noexcept {
        ++mappings;
        return ::foundation::os::Visit::proceed;
    };
    static_cast<void>(
        ::fixy::os::for_each_file_line<512>(kTest.cap().io, kTest.cap().block, "/proc/self/maps", count_line)
            .expect("the bench reads its own mappings"));
    return Held{bench::detail::leading_number(bench::detail::value_of_line(rollup.view(), "Anonymous:"))
                    .expect("the kernel gives the anonymous memory"),
                mappings};
}

// Writes some KiB of the stack of the calling thread.
template <std::size_t Kibibytes>
[[gnu::noinline]] void touch_stack() noexcept {
    ::fixy::FixedArray<std::uint8_t, Kibibytes * 1024> bytes{};
    bench::do_not_optimize(bytes);
}

// How much more the one count is than the other one, which can be less than zero.
[[nodiscard]] std::int64_t growth_of(std::uint64_t before, std::uint64_t now) noexcept {
    return ::fixy::narrow<std::int64_t>(now).expect("a count of a process is small")
         - ::fixy::narrow<std::int64_t>(before).expect("a count of a process is small");
}

void print_held(::fixy::TextView when, Held const& before) noexcept {
    Held const now = read_held();
    bench::print("  {}: {} KiB and {} mappings more than before\n", when, growth_of(before.kibibytes, now.kibibytes),
                 growth_of(before.mappings, now.mappings));
}

// The memory of the process behind a call of 8 bodies that each touch some KiB of their stack.
// kIsKept says whether the threads belong to an owner.  Each body waits until all of them run,
// so each form has 8 stacks at one time, and no thread takes the stack of one that ended.
template <std::size_t Kibibytes, bool kIsKept>
void print_memory_of_a_call() noexcept {
    auto const pause = ::fixy::time::mint_bounded_sleep<2000000000>(kTest);
    ::fixy::thread::ThreadOptions const options{};
    // The first block of the heap, the first read and the first line take memory of their own.
    static_cast<void>(::fixy::mint_box<std::uint64_t>(kTest.cap().alloc, std::uint64_t{0}));
    print_held("before", read_held());
    Held const before = read_held();
    ::fixy::Atomic<std::uint32_t> running{0};
    auto const body = [&running](::fixy::thread::BesideIndex) noexcept {
        static_cast<void>(running.fetch_add_acq_rel(1));
        while (running.load_acquire() != 8)
            CRUCIBLE_SPIN_PAUSE;
        touch_stack<Kibibytes>();
    };
    auto const count = ::fixy::thread::BesideCount<8>::check(std::size_t{8}).expect("the count of the row");
    bench::print("{} threads, bodies of {} KiB:\n", kIsKept ? ::fixy::TextView{"kept"} : ::fixy::TextView{"new"},
                 Kibibytes);
    if constexpr (kIsKept) {
        auto threads = ::fixy::thread::mint_parked_threads<8>(kCtx, options);
        ::fixy::thread::run_beside_each(kCtx, threads, count, body, []() noexcept {}).expect("the threads start");
        print_held("right after the call", before);
        static_cast<void>(pause.sleep_for(2000000000));
        print_held("2 s later", before);
    } else {
        ::fixy::thread::run_beside_each(kCtx, options, count, body, []() noexcept {}).expect("the threads start");
        print_held("right after the call", before);
        static_cast<void>(pause.sleep_for(2000000000));
        print_held("2 s later", before);
    }
    print_held("at the end", before);
}

// Each form runs in a process of its own: the first argument is memory, and the second one
// names the form.
[[nodiscard]] bool print_memory_form(::fixy::TextView form) noexcept {
    if (form == ::fixy::TextView{"new-4"}) {
        print_memory_of_a_call<4, false>();
    } else if (form == ::fixy::TextView{"kept-4"}) {
        print_memory_of_a_call<4, true>();
    } else if (form == ::fixy::TextView{"new-256"}) {
        print_memory_of_a_call<256, false>();
    } else if (form == ::fixy::TextView{"kept-256"}) {
        print_memory_of_a_call<256, true>();
    } else {
        return false;
    }
    return true;
}

}  // namespace

int main() {
    for (::fixy::CText const first : ::fixy::os::args().get(1)) {
        if (first.view() != ::fixy::TextView{"memory"}) continue;
        return print_memory_form(::fixy::os::args().get(2).value_or(::fixy::CText{""}).view()) ? 0 : 2;
    }
    bench::JsonTail const json = bench::env_json();
    bench::Spread const spread = bench::Spread::of_calling_thread();
    Reports reports{};
    if (spread.source() != bench::SpreadSource::Claim || spread.count() <= kMostThreads) {
        bench::print("  no claim of nine cores: no row\n");
    } else {
        bench::pin_calling_thread_to(spread.of_slot(bench::ThreadSlot{0}).expect("a claim has slot 0"))
            .expect("the pin of the main thread to slot 0");
        add_rows<2>(reports, spread);
        add_rows<4>(reports, spread);
        add_rows<8>(reports, spread);
    }
    bench::emit_reports(reports.view(), json);
    return 0;
}
