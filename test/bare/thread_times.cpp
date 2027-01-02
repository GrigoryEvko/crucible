// The times of the start and of the end of some threads, and the memory that stays behind them.
//
// test/bare/CMakeLists.txt links the source two times: as bare_thread_times with the threads of test/bare/, and as
// hosted_thread_times with the ones of the C library.  Both programs run the same thread door of fixy with the same
// bodies, so a difference between them is the one of the raw door.
//
// Rows
//   Each row makes one call of run_beside_each again and again, for 1, 2, 4, 8, 16 and 128 threads.  A body only
//   reads the clock.  The row prints the median, the slowest 1 % and the three slowest calls in microseconds, and
//   the median of the time from the begin of the call to the begin of its last body.
//     one CPU each   the thread k runs on the CPU k of the process, after the one of the caller
//     shared mask    each thread can use each CPU of the process but the one of the caller
//     free caller    the threads of the first placement, and a caller that can use each CPU of the process
//   The caller is a thread of the door.  In the first two placements it runs on the first CPU of the process.  Its
//   first call has a row of its own, because it touches code and data that no call touched before.
//
// Kept threads
//   The rows of the kept threads make kKeptCalls calls of run_beside_each on threads that wait for them, for 2 to 8
//   threads, and give the time of one call.  Each row takes kKeptRounds sets of threads, because the place of a set
//   in memory changes its times.
//
// Memory
//   Before the rows, the program makes three calls of each count.  After each count it prints the anonymous memory,
//   the page tables and the mappings of the process, and the ones before the first call.  At the end it prints the
//   most resident memory of the process.
//
// Run both programs in turns on reserved cores:
//     python3 utils/bin/loop bench --cores 16 --command -- bare_thread_times

#include "../door_keys.h"
#include "BareLibrary.h"
#include "NumberBehind.h"

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/os/ParkedThreads.h>
#include <fixy/os/Sched.h>
#include <fixy/os/ThreadTasks.h>
#include <fixy/os/Time.h>
#include <foundation/core/Algorithms.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Effect.h>
#include <foundation/os/File.h>

#include <cstddef>
#include <cstdint>

namespace {

namespace eff = ::foundation::effects;
using ::fixy::thread::ThreadOptions;
using ::fixy::thread::ThreadPlacement;
using ::foundation::algebra::lattices::AffinityLattice;
using ::foundation::algebra::lattices::AffinityMask;

using WorkerCtx =
    eff::Ctx<eff::Bg,
             eff::Row<eff::Effect::Bg, eff::Effect::Alloc, eff::Effect::IO, eff::Effect::Block, eff::Effect::Nondet>>;
[[nodiscard]] constexpr WorkerCtx grant_worker() noexcept { return WorkerCtx{eff::testing::bg()}; }
constexpr std::size_t kWarmup = 20;
constexpr std::size_t kMostSamples = 1000;
constexpr std::size_t kKeptCalls = 64;
constexpr std::size_t kKeptRounds = 20;

// The CPUs of the process: the first one for the caller, and the others for the threads.
struct Cpus final {
    AffinityMask all{};
    AffinityMask caller{};
    AffinityMask threads{};
};
[[nodiscard]] Cpus split_cpus() noexcept {
    constexpr ::fixy::ColdInitCtx startup{eff::testing::init()};
    Cpus cpus{.all = ::fixy::sched::read_affinity(
                         startup, crucible::test::door_key_v<crucible::test::DoorCall::sched_getaffinity>)
                         .expect("the kernel gives the CPUs of a thread")};
    for (auto const cpu : cpus.all) {
        AffinityMask const one = ::foundation::algebra::lattices::mask_of_cpu(cpu).expect("a CPU of a mask has a mask");
        if (cpus.caller.is_empty())
            cpus.caller = one;
        else
            cpus.threads = AffinityLattice::join(cpus.threads, one);
    }
    return cpus;
}

[[nodiscard]] std::uint64_t read_nanoseconds() noexcept {
    eff::cap::Nondet const nondet = eff::extract_bare_from_ctx<eff::Effect::Nondet>(grant_worker());
    auto const clock = ::fixy::time::mint_clock_reader<::fixy::ClockSource_v::Monotonic>(grant_worker());
    return clock.read(nondet).expect("the monotonic clock gives a reading").peek();
}

// The times of one call in nanoseconds: up to its return, and up to the begin of its last body.
struct CallTimes final {
    std::uint64_t whole = 0;
    std::uint64_t to_last_begin = 0;
};
template <std::size_t Count>
CallTimes call_threads(ThreadOptions const& options) noexcept {
    ::fixy::Atomic<std::uint64_t> last_begin{0};
    std::uint64_t const began = read_nanoseconds();
    ::fixy::thread::run_beside_each(
        grant_worker(), options, ::fixy::thread::BesideCount<Count>::check(Count).expect("the count of the row"),
        [&last_begin](::fixy::thread::BesideIndex) noexcept {
            static_cast<void>(last_begin.fetch_max_acq_rel(read_nanoseconds()));
        },
        []() noexcept {})
        .expect("the host starts each thread");
    std::uint64_t const ended = read_nanoseconds();
    return CallTimes{.whole = ended - began, .to_last_begin = last_begin.load_acquire() - began};
}

using Times = ::fixy::FixedArray<std::uint64_t, kMostSamples>;

// The time at a rank of the first samples, from the shortest one on.  Complexity: O(n * n) in the samples.
[[nodiscard]] double microseconds_at(Times const& times, std::size_t samples, std::size_t rank) noexcept {
    for (std::uint64_t const time : times.view().prefix_up_to(samples)) {
        std::size_t shorter = 0;
        std::size_t equal = 0;
        for (std::uint64_t const other : times.view().prefix_up_to(samples)) {
            if (other < time) ++shorter;
            if (other == time) ++equal;
        }
        if (shorter <= rank && rank < shorter + equal) return static_cast<double>(time) / 1000;
    }
    ::fixy::unreachable();
}

template <std::size_t Count>
void print_row(::fixy::TextView placement, ThreadOptions const& options, std::size_t samples) noexcept {
    for (std::size_t warm = 0; warm < kWarmup; ++warm)
        static_cast<void>(call_threads<Count>(options));
    Times times{};
    Times begins{};
    for (std::size_t sample = 0; sample < samples; ++sample) {
        CallTimes const call = call_threads<Count>(options);
        ::fixy::Index<kMostSamples> const place =
            ::fixy::Index<kMostSamples>::check(sample).expect("a sample of the row");
        times.set(place, call.whole);
        begins.set(place, call.to_last_begin);
    }
    ::fixy::report(::fixy::Sink::Out,
                   "{} {}: median {} us, slowest 1 % {} us, slowest {} us, then {} and {} us, last begin {} us\n",
                   placement, Count, microseconds_at(times, samples, samples / 2),
                   microseconds_at(times, samples, samples * 99 / 100), microseconds_at(times, samples, samples - 1),
                   microseconds_at(times, samples, samples - 2), microseconds_at(times, samples, samples - 3),
                   microseconds_at(begins, samples, samples / 2));
}

// The rows of the calls on kept threads, in nanoseconds.
template <std::size_t Count>
void print_kept_row(ThreadOptions const& options) noexcept {
    Times times{};
    std::size_t sample = 0;
    for (std::size_t round = 0; round < kKeptRounds; ++round) {
        auto threads = ::fixy::thread::mint_parked_threads<Count>(grant_worker(), options);
        auto const call = [&threads]() noexcept {
            ::fixy::thread::run_beside_each(
                grant_worker(), threads,
                ::fixy::thread::BesideCount<Count>::check(Count).expect("the count of the row"),
                [](::fixy::thread::BesideIndex) noexcept {}, []() noexcept {})
                .expect("the owner gives each body a thread");
        };
        for (std::size_t warm = 0; warm < kKeptCalls; ++warm)
            call();
        for (std::size_t index = 0; index < kMostSamples / kKeptRounds; ++index) {
            std::uint64_t const began = read_nanoseconds();
            for (std::size_t one = 0; one < kKeptCalls; ++one)
                call();
            std::uint64_t const ended = read_nanoseconds();
            times.set(::fixy::Index<kMostSamples>::check(sample).expect("a sample of the row"),
                      (ended - began) * 1000 / kKeptCalls);
            ++sample;
        }
    }
    ::fixy::report(::fixy::Sink::Out, "kept call {}: median {} ns, slowest 1 % {} ns, slowest {} ns\n", Count,
                   microseconds_at(times, kMostSamples, kMostSamples / 2),
                   microseconds_at(times, kMostSamples, kMostSamples * 99 / 100),
                   microseconds_at(times, kMostSamples, kMostSamples - 1));
}

struct Held final {
    std::uint64_t kibibytes = 0;
    std::uint64_t page_tables = 0;
    std::uint64_t mappings = 0;
};
[[nodiscard]] Held read_held() noexcept {
    auto const test = eff::testing::test();
    ::fixy::FixedText<4096> rollup{};
    ::foundation::os::read_file(test.io, test.block, "/proc/self/smaps_rollup", rollup)
        .expect("the program reads its own memory");
    ::fixy::FixedText<65536> maps{};
    ::foundation::os::read_file(test.io, test.block, "/proc/self/maps", maps).expect("the program reads its maps");
    std::uint64_t lines = 0;
    for (char const character : maps.view())
        lines += character == '\n' ? std::uint64_t{1} : std::uint64_t{0};
    ::fixy::FixedText<8192> status{};
    ::foundation::os::read_file(test.io, test.block, "/proc/self/status", status)
        .expect("the program reads its status");
    return Held{.kibibytes = ::crucible::test::bare::number_behind(rollup.view(), ::fixy::TextView{"Anonymous:"}),
                .page_tables = ::crucible::test::bare::number_behind(status.view(), ::fixy::TextView{"VmPTE:"}),
                .mappings = lines};
}

template <std::size_t Count>
void print_memory(Held const& before, ThreadOptions const& options) noexcept {
    for (std::uint32_t call = 0; call < 3; ++call)
        static_cast<void>(call_threads<Count>(options));
    Held const now = read_held();
    ::fixy::report(::fixy::Sink::Out,
                   "after calls of {} threads: {} KiB, {} KiB of page tables, {} mappings, and before {}, {}, {}\n",
                   Count, now.kibibytes, now.page_tables, now.mappings, before.kibibytes, before.page_tables,
                   before.mappings);
}

void print_rows(::fixy::TextView placement, ThreadOptions const& options) noexcept {
    print_row<1>(placement, options, 1000);
    print_row<2>(placement, options, 1000);
    print_row<4>(placement, options, 600);
    print_row<8>(placement, options, 400);
    print_row<16>(placement, options, 200);
    print_row<128>(placement, options, 40);
}

void print_all(Cpus const& cpus) noexcept {
    ThreadOptions const each{.affinity = cpus.threads, .placement = ThreadPlacement::OneCpuEach};
    ThreadOptions const shared{.affinity = cpus.threads, .placement = ThreadPlacement::SharedMask};
    Held const before = read_held();
    ::fixy::report(::fixy::Sink::Out, "the first call: {} us\n",
                   static_cast<double>(call_threads<1>(each).whole) / 1000);
    print_memory<1>(before, each);
    print_memory<8>(before, each);
    print_memory<128>(before, each);
    print_rows("one CPU each", each);
    print_rows("shared mask", shared);
    ::fixy::thread::run_joined(grant_worker(), ThreadOptions{.affinity = cpus.all}, [&each]() noexcept {
        print_rows("free caller", each);
    }).expect("the host starts the caller of the rows");
    print_kept_row<2>(each);
    print_kept_row<3>(each);
    print_kept_row<4>(each);
    print_kept_row<5>(each);
    print_kept_row<6>(each);
    print_kept_row<7>(each);
    print_kept_row<8>(each);
    auto const test = eff::testing::test();
    ::fixy::FixedText<8192> status{};
    ::foundation::os::read_file(test.io, test.block, "/proc/self/status", status)
        .expect("the program reads its status");
    ::fixy::report(::fixy::Sink::Out, "the most resident memory: {} KiB\n",
                   ::crucible::test::bare::number_behind(status.view(), ::fixy::TextView{"VmHWM:"}));
}

}  // namespace

std::uint8_t crucible::test::bare::run_bare_program() noexcept {
    Cpus const cpus = split_cpus();
    if (cpus.threads.is_empty()) {
        ::fixy::report(::fixy::Sink::Err, "[skipped] the process has one CPU\n");
        return 0;
    }
    ::fixy::thread::run_joined(grant_worker(), ThreadOptions{.affinity = cpus.caller}, [&cpus]() noexcept {
        print_all(cpus);
    }).expect("the host starts the caller of the rows");
    return 0;
}
