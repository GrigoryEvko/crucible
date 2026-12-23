// The calibration of the profile of a host (fixy/os/HostProfile.h).  The run
// measures the host one time and writes the profile into the directory of its
// first argument or of the reserved argument of loop bench, under the name of
// the identity of the host, and it prints the text of the profile.
//
// Measures
//   handoff     the median one-way latency of a cache line between a CPU of
//               each pair of groups: a ping-pong of kRoundsPerBatch round
//               trips in each of kBatches batches, after one batch of warm-up.
//               A group to itself pairs its first CPU with a CPU of another
//               core of the group, or with the SMT sibling of the first CPU
//               when the group has one core.  The groups are the L3 groups of
//               the topology.  When the topology gives one L3 group or none
//               for more than 8 cores, as in a VM that hides its dies, the
//               groups come from the latencies: the lowest core left seeds a
//               group, and each core within 1.5 times the nearest core of the
//               seed joins it.
//   bandwidth   the stream bandwidth of the first core of the run, of the
//               cores of its die and of the cores of its node: each thread
//               reads, writes and copies a buffer of its own that it
//               allocates and touches on its core, so the pages are local.
//               The die takes at most 16 threads and the node at most 32, one
//               on each core.  A run on fewer cores, such as a claim of one
//               core, measures the cores that it has, and the profile states
//               the count of the threads of each scope.  The bandwidth is the
//               bytes of all threads over the time of the slowest thread.
//               The writes and the copies run two times: with plain stores,
//               and with stores past the caches, which read no line first
//               (foundation/os/MemoryLevel.h).  The profile records both, and
//               the floor of each stream is the larger.  Each stream runs
//               five rounds after a barrier of its threads, and the profile
//               keeps the best round, because the load of the host only
//               lowers a rate.  The run prints each round: its rate, the most
//               steal of a core of the scope, and the most run delay of a
//               thread, as loop bench reads them.
//   ladders     the rate of the first core of the run for each access
//               pattern of a memory symbol: two reads, a copy and a fill, the
//               copy and the fill with plain stores and with stores past the
//               caches.  Each ladder measures each power of two of the
//               working set from 4 KiB to four times the cache of level 3
//               that CPUID names, with the minimal loop of its pattern, the
//               fastest of its samples.  A point whose set fits in the
//               caches holds its rate in bytes for each 1000 cycles of the
//               core, from the clock of the core at that point, and a later
//               point in MB/s.  Each point keeps the faster rate of the run
//               and of the kept profile of the host, and the profile keeps
//               the load of the host in each of the runs.  Then the load-to-use
//               latency of the cache of level 1, in cycles of the core: a
//               chase of addresses in 4 KiB, where each load gives the
//               address of the next one.
//   wait        the time of one PAUSE on x86_64 (one YIELD on aarch64), and
//               for each word arm that the core offers, the median wake
//               latency of a handoff in one group that waits with the arm.
//   interference
//               two cores write their own word 64 bytes apart and 128 bytes
//               apart.  128 when the near pair takes more than 1.15 times the
//               time of the far pair, else 64.
//   futex wake  the median time from a wake of a futex to the return of a
//               wait on another core of one group, for a waiter that sleeps
//               in the kernel: the waker waits 50 microseconds before each
//               wake.
//   trust       the confidence of the SMT level from a sample of each group
//               of the run: one CPU with a sibling, the handoff of the pair
//               against the handoff to a CPU of another core of the group,
//               and the speed of two loops on the multiplier of the pair at
//               once against one alone, each timed by the CPU clock of its
//               thread, the least of three runs (sibling_confidence_of).  The level
//               takes the one answer of the groups, and two answers keep it
//               as it was.  The L3 group level is measured when the handoff
//               in each group is below three quarters of each handoff out of
//               it, and contradicted else.  The trust covers the CPUs of the
//               groups of the run, and it speaks for no other CPU (the
//               coverage of fixy/os/MachineModel.h).  Each answer folds into
//               the trust of the kept profile of the host when that trust
//               covered the same CPUs (observe_confidence), so a second run
//               that measures the same answer makes the level stable.
//   The clock under load stays unmeasured: it needs the APERF and MPERF
//   registers, which a process with no root cannot read.
//
// Stability
//   On a VM whose vCPUs float over the cores of the host, the matrix of one
//   run can differ from the matrix of the next.  The profile of such a host
//   holds the measures of its one run, and the trust of each run since the
//   identity of the host last changed.  A run is thus also the probe of the
//   drift: a contradicted SMT level whose pairs start to slow each other
//   becomes measured again.
//
// Command
//   On a quiet host with no claim, so the run can pin a thread to each CPU:
//
//       ./build-bench/bench/bench_host_calibrate ~/.cache/crucible/host-profiles
//       ./build-bench/bench/bench_host_calibrate /scratch/profiles
//
//   The argument names the directory of the host profiles, such as the
//   directory of the user that the vessel and loop bench give each load of
//   the host facts.  With no argument, the run takes the reserved argument
//   --crucible-host-profile-directory that loop bench gives it.  The run makes
//   each missing directory of the path first.  With neither, the run writes
//   no profile.  It prints the load of the host at its start and at its end,
//   so a reader can judge the measures of a busy host, and the profile holds
//   the load of the host in each of its calibrations.  The argument check
//   runs the test of the placements of the edge point of the L1 and the test
//   of the load of the host, and measures nothing (the test
//   bench_host_calibrate_check).

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/os/Args.h>
#include <fixy/os/Fs.h>
#include <fixy/os/Futex.h>
#include <fixy/os/HostProfile.h>
#include <fixy/os/MachineModel.h>
#include <fixy/os/Path.h>
#include <fixy/os/ThreadTasks.h>
#include <fixy/os/Time.h>
#include <fixy/os/Topology.h>
#include <foundation/Simd.h>
#include <foundation/algebra/lattices/AffinityLattice.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Region.h>
#include <foundation/effects/Ctx.h>
#include <foundation/os/Cpuid.h>
#include <foundation/os/File.h>
#include <foundation/os/MemoryLevel.h>
#include <foundation/os/PathText.h>
#include <foundation/os/SpinHint.h>

#include <cstddef>
#include <cstdint>
#include <utility>

#include "bench_harness.h"

namespace {

namespace eff = ::foundation::effects;
namespace os = ::foundation::os;
using namespace ::fixy::topology;
using ::foundation::algebra::lattices::AffinityLattice;

constexpr ::fixy::TestRunnerCtx kTest{eff::testing::test()};

// The handoff.
constexpr std::size_t kRoundsPerBatch = 256;
constexpr std::size_t kBatches = 33;

// The bandwidth: the bytes of all threads of one scope, the most bytes of one
// thread, and the passes of each stream.  A thread streams its part of
// kScopeBytes, at most kThreadBytes.  That is eight times the largest L3
// cache of one group of the bench hosts, 32 MiB, so each stream leaves the
// caches, and a scope of few threads does not hold the whole scope.
constexpr std::size_t kScopeBytes = std::size_t{1} << 30;
constexpr std::size_t kThreadBytes = std::size_t{1} << 28;
constexpr std::size_t kPasses = 4;

// The most threads of a die and of a node.
constexpr std::size_t kDieThreads = 16;
constexpr std::size_t kNodeThreads = 32;

// The interference: the writes of each thread.
constexpr std::size_t kInterferenceWrites = std::size_t{1} << 22;

// The line of a ping-pong.  Each round trip moves the word through two values.
struct alignas(64) PingLine {
    ::fixy::Atomic<std::uint32_t> word{0};
};

// A wait of the pong side for a value of the word.
enum class WaitKind : std::uint8_t {
    Pause,
    Arm,
};

// The median of a list of samples.  Complexity: O(n^2) for n samples.
template <std::size_t Capacity>
[[nodiscard]] std::uint64_t median_of(::fixy::FixedList<std::uint64_t, Capacity> const& samples) noexcept {
    ::fixy::View<std::uint64_t const> const view = samples.view();
    std::size_t const rank = view.size() / 2;
    for (std::uint64_t const value : view) {
        std::size_t below = 0;
        std::size_t at_or_below = 0;
        for (std::uint64_t const other : view) {
            below += other < value ? 1 : 0;
            at_or_below += other <= value ? 1 : 0;
        }
        if (below <= rank && at_or_below > rank) return value;
    }
    return 0;
}

void pin_to(::fixy::CpuIndex cpu) noexcept {
    bench::pin_calling_thread_to(cpu).expect("the pin of a thread of the calibration to a CPU of the host");
}

// The median one-way latency in nanoseconds of a ping-pong between the two
// CPUs.  The pong side waits with the pause loop, or with the word arm.
[[nodiscard]] std::uint32_t measure_handoff(::fixy::CpuIndex from, ::fixy::CpuIndex to, WaitKind kind,
                                            os::OfferedSpinArm arm) noexcept {
    ::fixy::BgLoadCtx const ctx{eff::testing::bg()};
    PingLine line{};
    std::uint32_t const total = static_cast<std::uint32_t>((kBatches + 1) * kRoundsPerBatch);
    auto ping = [&line, from]() noexcept {
        pin_to(from);
        ::fixy::FixedList<std::uint64_t, kBatches> batches{};
        std::uint32_t value = 0;
        for (std::size_t batch = 0; batch <= kBatches; ++batch) {
            std::uint64_t const started_ns = bench::detail::read_monotonic_ns();
            for (std::size_t round = 0; round < kRoundsPerBatch; ++round) {
                value += 1;
                line.word.store_release(value);
                value += 1;
                while (line.word.load_acquire() != value) {
                    CRUCIBLE_SPIN_PAUSE;
                }
            }
            std::uint64_t const ended_ns = bench::detail::read_monotonic_ns();
            if (batch == 0) continue;
            static_cast<void>(batches.append((ended_ns - started_ns) / (2 * kRoundsPerBatch)).expect("a batch"));
        }
        return median_of(batches);
    };
    auto pong = [&line, to, kind, arm, total]() noexcept {
        pin_to(to);
        for (std::uint32_t round = 0; round < total; ++round) {
            std::uint32_t const expected = 2 * round + 1;
            if (kind == WaitKind::Arm) {
                while (line.word.load_acquire() != expected) {
                    static_cast<void>(
                        os::wait_for_change(line.word, expected - 1, os::read_spin_counter() + 1000000, arm));
                }
            } else {
                while (line.word.load_acquire() != expected) {
                    CRUCIBLE_SPIN_PAUSE;
                }
            }
            line.word.store_release(expected + 1);
        }
    };
    auto const results =
        ::fixy::thread::run_joined_raw_probe(ctx, kTest, "the two sides of a ping-pong share its line",
                                             ::fixy::thread::ThreadOptions{}, std::move(ping), std::move(pong))
            .expect("the two threads of a ping-pong start and join");
    std::uint64_t const latency = results.at(::foundation::core::index<0>());
    return ::fixy::narrow<std::uint32_t>(latency).value_or(0xFFFFFFFF);
}

// A CPU of the group on another core than first, or no CPU.
[[nodiscard]] ::fixy::Option<::fixy::CpuIndex> core_partner_in(Topology const& topology, AffinityMask const& group,
                                                               ::fixy::CpuIndex first) noexcept {
    AffinityMask const siblings = topology.siblings_of(first);
    for (::fixy::CpuIndex const cpu : group) {
        if (cpu != first && !siblings.holds(cpu)) return ::fixy::Option<::fixy::CpuIndex>::some(cpu);
    }
    return ::fixy::none;
}

// A CPU of the group on another core than first, else the SMT sibling of
// first, else no CPU.
[[nodiscard]] ::fixy::Option<::fixy::CpuIndex> partner_in(Topology const& topology, AffinityMask const& group,
                                                          ::fixy::CpuIndex first) noexcept {
    ::fixy::Option<::fixy::CpuIndex> const core = core_partner_in(topology, group, first);
    return core.is_some() ? core : topology.siblings_of(first).first();
}

// The groups of the matrix (the measures), each cut to the CPUs that the
// process may run on, as the affinity of its start gives them.  A group with
// no such CPU drops out.  Complexity: the handoffs of the cores times the
// groups for a flat topology.
[[nodiscard]] ::fixy::HeapArray<AffinityMask> groups_of(Topology const& topology,
                                                        AffinityMask const& allowed) noexcept {
    ::fixy::View<AffinityMask const> const l3 = topology.l3_groups();
    AffinityMask const cores = one_cpu_of_each_free_core(topology, allowed, AffinityMask{});
    ::fixy::FixedList<AffinityMask, 256> found{};
    if (l3.size() >= 2 || cores.popcount() <= 8) {
        for (AffinityMask const& group : l3) {
            AffinityMask const kept = AffinityLattice::meet(group, allowed);
            if (!kept.is_empty() && found.append(kept).is_err()) break;
        }
        if (found.size() == 0) static_cast<void>(found.append(AffinityLattice::meet(topology.online_cpus(), allowed)));
        ::fixy::HeapArray<AffinityMask> groups = ::fixy::mint_heap_array(
            kTest.cap().alloc,
            ::fixy::HeapCount<AffinityMask>::expect_fits(found.size(), "the count of the test fits a layout"),
            AffinityMask{});
        std::size_t position = 0;
        for (AffinityMask const& group : found.view()) {
            groups.set(position, group);
            ++position;
        }
        return groups;
    }
    AffinityMask left = cores;
    while (!left.is_empty()) {
        ::fixy::CpuIndex const seed = left.first().expect("the loop runs on a mask with a CPU");
        ::fixy::FixedList<std::uint64_t, 1024> row{};
        std::uint32_t nearest = 0xFFFFFFFF;
        for (::fixy::CpuIndex const cpu : left) {
            std::uint32_t const latency =
                cpu == seed ? 0 : measure_handoff(seed, cpu, WaitKind::Pause, os::spin_choice_of_process().word);
            static_cast<void>(row.append(latency).expect("a row of at most 1024 cores"));
            if (cpu != seed) nearest = ::fixy::min(nearest, latency);
        }
        AffinityMask group{};
        std::size_t position = 0;
        for (::fixy::CpuIndex const cpu : left) {
            std::uint64_t const latency = *row.view().get(position).expect("a latency of each core");
            if (cpu == seed || latency * 2 <= std::uint64_t{nearest} * 3) {
                group = AffinityLattice::join(
                    group, ::foundation::algebra::lattices::mask_of_cpu(cpu).value_or(AffinityMask{}));
                group = AffinityLattice::join(group, AffinityLattice::meet(topology.siblings_of(cpu), allowed));
            }
            ++position;
        }
        left = AffinityLattice::difference(left, group);
        if (found.append(group).is_err()) break;
    }
    ::fixy::HeapArray<AffinityMask> groups = ::fixy::mint_heap_array(
        kTest.cap().alloc,
        ::fixy::HeapCount<AffinityMask>::expect_fits(found.size(), "the count of the test fits a layout"),
        AffinityMask{});
    std::size_t position = 0;
    for (AffinityMask const& group : found.view()) {
        groups.set(position, group);
        ++position;
    }
    return groups;
}

// The streams of the bandwidth, in the order of their runs.  Each stream runs
// kRounds rounds of kPasses passes.  The load of the host only lowers a rate,
// so the profile keeps the best round of each stream.
enum class Stream : std::uint8_t {
    Read,
    Write,
    Copy,
    WritePastCaches,
    CopyPastCaches,
};
inline constexpr std::size_t kStreamCount = 5;
inline constexpr std::size_t kRounds = 5;
inline constexpr ::fixy::FixedArray<Stream, kStreamCount> kStreams{Stream::Read, Stream::Write, Stream::Copy,
                                                                   Stream::WritePastCaches, Stream::CopyPastCaches};
inline constexpr ::fixy::FixedArray<::fixy::TextView, kStreamCount> kStreamNames{
    "read", "write", "copy", "write past the caches", "copy past the caches"};
using StreamSlot = ::fixy::Index<kStreamCount>;
using RoundIndex = ::fixy::Index<kRounds>;

// The nanoseconds of one tick of the steal column of /proc/stat (USER_HZ).
inline constexpr std::uint64_t kTickNs = 10000000;

// True for a stream that reads and writes each byte, whose traffic is two
// times its bytes.
[[nodiscard]] constexpr bool is_copy(Stream stream) noexcept {
    return stream == Stream::Copy || stream == Stream::CopyPastCaches;
}

// The facts of one round of one stream over each thread: the time of the
// slowest thread, the most steal of the core of a thread and the most run
// delay of a thread, in nanoseconds.  Each thread folds its own values into
// the maxima, so no thread writes a value that another thread writes.
struct RoundMaxima {
    ::fixy::Atomic<std::uint64_t> time_ns{0};
    ::fixy::Atomic<std::uint64_t> steal_ns{0};
    ::fixy::Atomic<std::uint64_t> delay_ns{0};
};
using StreamRounds = ::fixy::FixedArray<RoundMaxima, kRounds>;
using Rounds = ::fixy::FixedArray<StreamRounds, kStreamCount>;

// The run delay of the calling thread and the steal of its core so far, in
// nanoseconds.
struct ThreadFacts {
    std::uint64_t steal_ns = 0;
    std::uint64_t delay_ns = 0;
};

// The facts of the calling thread on the CPU at one reading, as loop bench
// and its harness read them: the run delay from the schedstat of the thread,
// and the steal of the core from the steal clock of the host when it loaded,
// else from the ticks of /proc/stat.  A file that does not read gives 0, as
// loop bench counts no steal for a core with no reading.
[[nodiscard]] ThreadFacts read_thread_facts(bench::detail::PauseFiles const& files, ::fixy::CpuIndex cpu) noexcept {
    ThreadFacts facts{};
    ::fixy::FixedText<128> schedstat{};
    if (bench::detail::read_proc_file_again(files.schedstat, schedstat).is_ok()) {
        ::fixy::Option<bench::ThreadDelay> const delay = bench::detail::schedstat_of_text(schedstat.view());
        facts.delay_ns = delay.match([](bench::ThreadDelay const& held) noexcept { return held.run_delay_ns; },
                                     []() noexcept { return std::uint64_t{0}; });
    }
    std::uint32_t const number = std::uint32_t{cpu.raw()};
    if (bench::detail::has_steal_clock(files)) {
        ::fixy::FixedList<bench::ClockSteal, bench::kStealCores> clock{};
        bench::detail::read_clock_steals(files, 0, clock);
        for (bench::ClockSteal const& core : clock) {
            if (core.cpu == number && core.is_whole) facts.steal_ns = core.ns;
        }
        return facts;
    }
    ::fixy::FixedText<bench::detail::kStatBytes> stat{};
    if (bench::detail::read_proc_file_again(files.stat, stat).is_ok()) {
        facts.steal_ns = bench::detail::steal_ticks_of_stat(stat.view(), number).value_or(0) * kTickNs;
    }
    return facts;
}

// One round of a stream over the buffers of a thread (defined after
// run_streams).
void run_round(Stream stream, ::fixy::HeapArray<os::MemoryLine> const& source,
               ::fixy::HeapArray<os::MemoryLine>& target) noexcept;

// Waits until each of count threads arrived at the barrier of a phase.
void arrive(::fixy::Atomic<std::uint64_t>& arrivals, std::uint64_t target) noexcept {
    static_cast<void>(arrivals.fetch_add_acq_rel(1));
    while (arrivals.load_acquire() < target) {
        CRUCIBLE_SPIN_PAUSE;
    }
}

// The rounds of each stream of one thread on the CPU, over buffers of lines
// of its own, each round after a barrier of count threads.  The thread reads
// its facts before and after the time of each round, and it folds the time,
// the steal and the run delay of the round into rounds.  Complexity:
// kStreamCount times kRounds rounds of kPasses passes over the buffers.
void run_streams(::fixy::CpuIndex cpu, std::size_t lines, ::fixy::Atomic<std::uint64_t>& arrivals, std::uint64_t count,
                 Rounds& rounds) noexcept {
    pin_to(cpu);
    ::fixy::HeapArray<os::MemoryLine> source = ::fixy::mint_heap_array(
        kTest.cap().alloc, ::fixy::HeapCount<os::MemoryLine>::expect_fits(lines, "the count of the test fits a layout"),
        os::MemoryLine{1});
    ::fixy::HeapArray<os::MemoryLine> target =
        ::fixy::mint_heap_array(kTest.cap().alloc, ::fixy::HeapCount<os::MemoryLine>::of(source), os::MemoryLine{});
    bench::detail::PauseFiles const files = bench::detail::open_pause_files();
    std::uint64_t phase = 0;
    for (StreamSlot const stream_slot : ::fixy::IndexRange<kStreamCount>{}) {
        Stream const stream = kStreams.at(stream_slot);
        for (RoundIndex const round : ::fixy::IndexRange<kRounds>{}) {
            ++phase;
            arrive(arrivals, phase * count);
            ThreadFacts const before = read_thread_facts(files, cpu);
            std::uint64_t const started_ns = bench::detail::read_monotonic_ns();
            run_round(stream, source, target);
            std::uint64_t const time_ns = bench::detail::read_monotonic_ns() - started_ns;
            ThreadFacts const after = read_thread_facts(files, cpu);
            rounds.with_element(stream_slot, [round, time_ns, &before, &after](StreamRounds& stream_rounds) noexcept {
                stream_rounds.with_element(round, [time_ns, &before, &after](RoundMaxima& maxima) noexcept {
                    static_cast<void>(maxima.time_ns.fetch_max_acq_rel(time_ns));
                    static_cast<void>(maxima.steal_ns.fetch_max_acq_rel(after.steal_ns - before.steal_ns));
                    static_cast<void>(maxima.delay_ns.fetch_max_acq_rel(after.delay_ns - before.delay_ns));
                });
            });
        }
    }
    bench::do_not_optimize(target);
}

// One round of a stream over the buffers of a thread: kPasses passes.  The
// write and the copy streams are loops of this unit, as the read stream is,
// so they measure the host and not the memset or the memcpy of the program.
// The unit compiles with -fno-tree-loop-distribute-patterns
// (bench/CMakeLists.txt), so GCC turns no loop into a call of those symbols.
// The run of each pass past the caches fences its stores at its end, inside
// the time of the round.
void run_round(Stream stream, ::fixy::HeapArray<os::MemoryLine> const& source,
               ::fixy::HeapArray<os::MemoryLine>& target) noexcept {
    if (stream == Stream::Read) {
        std::uint64_t sum = 0;
        for (std::size_t pass = 0; pass < kPasses; ++pass) {
            for (os::MemoryLine const& line : source.view()) {
                for (std::uint64_t const word : line.words()) {
                    sum += word;
                }
            }
        }
        bench::do_not_optimize(sum);
        return;
    }
    if (stream == Stream::Write) {
        for (std::size_t pass = 0; pass < kPasses; ++pass) {
            os::MemoryLine const pattern{pass};
            target = ::fixy::with_mut(std::move(target), [&pattern](auto run) noexcept {
                for (os::MemoryLine& line : run) {
                    line = pattern;
                }
            });
        }
        return;
    }
    if (stream == Stream::Copy) {
        for (std::size_t pass = 0; pass < kPasses; ++pass) {
            target = ::fixy::with_mut(std::move(target), [&source](auto run) noexcept {
                auto read = source.view().begin();
                for (os::MemoryLine& line : run) {
                    line = *read;
                    ++read;
                }
            });
        }
        return;
    }
    if (stream == Stream::WritePastCaches) {
        for (std::size_t pass = 0; pass < kPasses; ++pass) {
            os::MemoryLine const pattern{pass + kPasses};
            target = ::fixy::with_mut(std::move(target), [&pattern](auto run) noexcept {
                os::PastCacheStores stores{};
                for (os::MemoryLine& line : run) {
                    stores.store(line, pattern);
                }
            });
        }
        return;
    }
    for (std::size_t pass = 0; pass < kPasses; ++pass) {
        target = ::fixy::with_mut(std::move(target), [&source](auto run) noexcept {
            os::PastCacheStores stores{};
            auto read = source.view().begin();
            for (os::MemoryLine& line : run) {
                stores.store(line, *read);
                ++read;
            }
        });
    }
}

// The megabytes per second of the bytes over the time.
[[nodiscard]] MegabytesPerSecond rate_of(std::uint64_t bytes, std::uint64_t nanoseconds) noexcept {
    if (nanoseconds == 0) return MegabytesPerSecond{0};
    return MegabytesPerSecond{::fixy::narrow<std::uint32_t>(bytes * 1000 / nanoseconds).value_or(0xFFFFFFFF)};
}

// The best rate of one stream over its rounds, of the bytes of each thread of
// a round, and a line for each round: its rate, the most steal of a core and
// the most run delay of a thread.  The slowest thread of a round gives the
// time of the round.  Complexity: linear in kRounds.
[[nodiscard]] MegabytesPerSecond best_rate_of(Rounds const& rounds, ::fixy::TextView scope, std::size_t stream_number,
                                              std::uint64_t bytes) noexcept {
    StreamSlot const stream_slot = StreamSlot::check(stream_number).expect("a stream of the list");
    Stream const stream = kStreams.at(stream_slot);
    ::fixy::TextView const name = kStreamNames.at(stream_slot);
    std::uint64_t const traffic = is_copy(stream) ? 2 * bytes : bytes;
    StreamRounds const& stream_rounds = rounds.at(stream_slot);
    MegabytesPerSecond best{0};
    for (RoundIndex const round : ::fixy::IndexRange<kRounds>{}) {
        RoundMaxima const& maxima = stream_rounds.at(round);
        MegabytesPerSecond const rate = rate_of(traffic, maxima.time_ns.load_acquire());
        bench::print("  bandwidth {} {} round {}: {} MB/s, steal {} us, run delay {} us\n", scope, name, round.raw(),
                     rate.raw(), maxima.steal_ns.load_acquire() / 1000, maxima.delay_ns.load_acquire() / 1000);
        if (best.raw() < rate.raw()) best = rate;
    }
    bench::print("  bandwidth {} {} keeps {} MB/s\n", scope, name, best.raw());
    return best;
}

// The bandwidth of one thread on each CPU of the list, each with its part of
// kScopeBytes, at most kThreadBytes: the best round of each stream.  Bound
// bounds the storage of the threads, and the list gives their count, so a
// list of fewer CPUs measures the CPUs that it holds, and the bandwidth
// states that count.  Complexity: one start and one join for each CPU of the
// list.
template <std::size_t Bound>
[[nodiscard]] StreamBandwidth measure_threads(::fixy::TextView scope,
                                              ::fixy::FixedList<::fixy::CpuIndex, Bound> const& cpus) noexcept {
    CRUCIBLE_PRE(cpus.size() > 0);
    eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Alloc>> const ctx{eff::testing::bg()};
    std::size_t const count = cpus.size();
    std::size_t const lines = ::fixy::min(kScopeBytes / count, kThreadBytes) / sizeof(os::MemoryLine);
    ::fixy::Atomic<std::uint64_t> arrivals{0};
    Rounds rounds{};
    bench::detail::PauseFiles const files = bench::detail::open_pause_files();
    bench::print("  bandwidth {}: the steal of a round comes from the {}\n", scope,
                 bench::detail::has_steal_clock(files) ? ::fixy::TextView{"steal clock of the host"}
                                                       : ::fixy::TextView{"steal ticks of /proc/stat"});
    auto const stream = [&arrivals, &rounds, cpus, lines, count](::fixy::thread::BesideIndex index) noexcept {
        ::fixy::CpuIndex const cpu = *cpus.view().get(index.raw()).expect("a thread of each CPU of the list");
        run_streams(cpu, lines, arrivals, count, rounds);
    };
    using Count = ::fixy::thread::BesideCount<Bound>;
    static_cast<void>(::fixy::thread::run_beside_each(ctx, ::fixy::thread::ThreadOptions{},
                                                      Count::check(count).expect("the list holds at most Bound CPUs"),
                                                      stream, []() noexcept {})
                          .expect("the threads of a stream start and join"));
    std::uint64_t const bytes = std::uint64_t{lines} * sizeof(os::MemoryLine) * count * kPasses;
    return StreamBandwidth{.threads = StreamThreads{::fixy::narrow<std::uint32_t>(count).value_or(0)},
                           .read = best_rate_of(rounds, scope, 0, bytes),
                           .write = best_rate_of(rounds, scope, 1, bytes),
                           .copy = best_rate_of(rounds, scope, 2, bytes),
                           .write_past_caches = best_rate_of(rounds, scope, 3, bytes),
                           .copy_past_caches = best_rate_of(rounds, scope, 4, bytes)};
}

// The bandwidth of the CPUs of a scope: one thread on each of the first CPUs
// of the mask, at most most of them.  The mask holds a CPU.
[[nodiscard]] StreamBandwidth measure_scope(::fixy::TextView scope, AffinityMask const& cpus,
                                            std::size_t most) noexcept {
    CRUCIBLE_PRE(!cpus.is_empty());
    ::fixy::FixedList<::fixy::CpuIndex, kNodeThreads> list{};
    for (::fixy::CpuIndex const cpu : cpus) {
        if (list.size() == most || list.append(cpu).is_err()) break;
    }
    return measure_threads(scope, list);
}

// The least bytes of one sample of a point of a ladder, and the bytes of the
// samples of a point in all, so a point takes at least kLeastSamples samples.
// A sample of 4 MiB takes at least 30 us, so the reads of the clock at its
// ends cost less than 0.1 % of it.
constexpr std::uint64_t kSampleBytes = std::uint64_t{4} << 20;
constexpr std::uint64_t kPointBytes = std::uint64_t{2} << 30;
constexpr std::uint64_t kLeastSamples = 16;

// The rate of the fastest of the samples of a point, of the bytes of one
// sample.  Complexity: samples calls of sample.
template <class Sample>
[[nodiscard]] MegabytesPerSecond fastest_rate_of_samples(std::uint64_t sample_bytes, std::uint64_t samples,
                                                         Sample sample) noexcept {
    std::uint64_t fastest_ns = ~std::uint64_t{0};
    for (std::uint64_t index = 0; index < samples; ++index) {
        std::uint64_t const started_ns = bench::detail::read_monotonic_ns();
        sample(index);
        fastest_ns = ::fixy::min(fastest_ns, bench::detail::read_monotonic_ns() - started_ns);
    }
    return rate_of(sample_bytes, fastest_ns);
}

// The lanes of one load of the loop of two reads: four words, 32 bytes.
using ReadLanes = ::foundation::simd::vec<std::uint64_t, 4>;

// The lines of a page of 4 KiB.
constexpr std::size_t kPageLines = 4096 / sizeof(os::MemoryLine);

// A placement of the target range in the room of a point: the gap between
// the end of the source range, rounded up to a page, and the first line of
// the target range (measure_point).  A gap of 6 KiB is the placement of each
// point, and the point at two times the L1 takes each placement
// (placements_of).
enum class TargetPlacement : std::uint8_t {
    AfterSixKiB,
    SamePageOffset,
    AfterTwoKiB,
    AfterTenKiB,
};
inline constexpr std::size_t kPlacementCount = 4;
inline constexpr ::fixy::FixedArray<TargetPlacement, kPlacementCount> kPlacements{
    TargetPlacement::AfterSixKiB, TargetPlacement::SamePageOffset, TargetPlacement::AfterTwoKiB,
    TargetPlacement::AfterTenKiB};
inline constexpr ::fixy::FixedArray<std::size_t, kPlacementCount> kPlacementGapLines{96, 64, 32, 160};

// The first line of the target range in the room of a point at a placement.
[[nodiscard]] constexpr std::size_t target_start_of(std::size_t range_lines, TargetPlacement placement) noexcept {
    std::size_t const gap =
        kPlacementGapLines.at(::fixy::Index<kPlacementCount>::check(static_cast<std::size_t>(placement))
                                  .expect("a placement of the enumeration"));
    return ::fixy::strict_add(::fixy::strict_align_up(range_lines, kPageLines), gap);
}

// The count of the placements of a point, the first ones of kPlacements: each
// placement for the point whose set is two times the L1, and the first one
// for each other point.  At that edge, half of the set stays in the L1 for
// some placements of the two ranges in the sets of the L1, and not for
// others, so a call of a bench can be faster than one placement of the
// ladder.  The point then keeps the fastest of its placements.
[[nodiscard]] constexpr std::size_t placements_of(std::uint64_t set_bytes, std::uint64_t level1_bytes) noexcept {
    return set_bytes == ::fixy::strict_mul(std::uint64_t{2}, level1_bytes) ? kPlacementCount : 1;
}

// The four registers of a fold of two reads.
struct ReadFolds {
    ReadLanes first{};
    ReadLanes second{};
    ReadLanes third{};
    ReadLanes fourth{};
};

// The fold of one line of each of the two ranges of two reads into four
// registers: two loads of 32 bytes of each line, with no chain between the
// four registers.
[[gnu::always_inline]] inline void fold_line_pair(os::MemoryLine const& left, os::MemoryLine const& right,
                                                  ReadFolds& folds) noexcept {
    ::fixy::View<std::uint64_t const, os::MemoryLine::word_count> const left_words = left.words();
    ::fixy::View<std::uint64_t const, os::MemoryLine::word_count> const right_words = right.words();
    auto left_parts = left_words.chunks<ReadLanes::size()>();
    auto right_parts = right_words.chunks<ReadLanes::size()>();
    auto left_part = left_parts.begin();
    auto right_part = right_parts.begin();
    folds.first = folds.first ^ ::foundation::simd::load<ReadLanes>(*left_part);
    ++left_part;
    folds.second = folds.second ^ ::foundation::simd::load<ReadLanes>(*left_part);
    folds.third = folds.third ^ ::foundation::simd::load<ReadLanes>(*right_part);
    ++right_part;
    folds.fourth = folds.fourth ^ ::foundation::simd::load<ReadLanes>(*right_part);
}

// The rate of the calling thread on its core for an access pattern at one
// working set: the fastest of the samples of the minimal loop of the
// pattern, in loops of this unit, as the streams do, over one room of lines
// that the thread allocates and touches on its core.  Two reads fold the
// lines of two ranges, each of half the set, into four registers of 32
// bytes with xor: two loads in each cycle with no chain between them.  A copy
// stores each line of one range of half the set into the other, and a fill
// stores a line into each line of the set, with plain stores or with a run
// of stores past the caches.
//
// The rate is the best that the core does, so a floor of a call from it is
// a lower bound of the time of the call.  Four choices serve that:
// - A sample is a count of traversals of the set of at least kSampleBytes,
//   so the start of a traversal costs nothing at a small set.
// - The rate is that of the fastest sample, and a call of a bench is no
//   longer than a sample.  So a tick or an exit to the hypervisor that a
//   long round would hold slows neither.
// - The target range starts a gap of the placement past the end of the
//   source range, rounded up to a page.  The gap of each point is 6 KiB.
//   Then a load and each store before it differ in their low 12 bits, so no
//   load waits on a store for a false dependence of 4K aliasing, which the
//   best case of a call does not pay either.
// - Each traversal ends in a barrier of the compiler, so no traversal folds
//   into another.
//
// The rate counts each byte that the loop reads and writes, so each
// traversal moves the bytes of the set.  Only the cold main body calls the
// function, so GCC would compile it as cold code, for size and with no
// vector: it is not inline and hot.  Complexity: kPointBytes bytes, or
// kLeastSamples traversals of a set larger than kPointBytes / kLeastSamples.
[[nodiscard, gnu::noinline, gnu::hot]] MegabytesPerSecond measure_point(LadderKind kind, std::uint64_t set_bytes,
                                                                        TargetPlacement placement) noexcept {
    bool const is_fill = kind == LadderKind::Fill || kind == LadderKind::FillPastCaches;
    std::size_t const range_lines = (is_fill ? set_bytes : set_bytes / 2) / sizeof(os::MemoryLine);
    std::size_t const target_start = is_fill ? 0 : target_start_of(range_lines, placement);
    std::uint64_t const traversals = ::fixy::max(std::uint64_t{1}, kSampleBytes / set_bytes);
    std::uint64_t const sample_bytes = ::fixy::strict_mul(set_bytes, traversals);
    std::uint64_t const samples = ::fixy::max(kLeastSamples, kPointBytes / sample_bytes);
    ::fixy::HeapArray<os::MemoryLine> room = ::fixy::mint_heap_array(
        kTest.cap().alloc,
        ::fixy::HeapCount<os::MemoryLine>::expect_fits(::fixy::strict_add(target_start, range_lines),
                                                       "the room of a point of a ladder fits a layout"),
        os::MemoryLine{1});
    if (kind == LadderKind::TwoReads) {
        ::fixy::View<os::MemoryLine const> const lefts =
            room.view().window(0, range_lines).expect("the room holds the source range");
        ::fixy::View<os::MemoryLine const> const rights =
            room.view().window(target_start, range_lines).expect("the room holds the target range");
        ReadLanes folded{};
        return fastest_rate_of_samples(
            sample_bytes, samples, [lefts, rights, traversals, &folded](std::uint64_t) noexcept {
                for (std::uint64_t traversal = 0; traversal < traversals; ++traversal) {
                    ReadFolds folds{};
                    for (auto const [left, right] :
                         lefts.walk().try_zip(rights.walk()).expect("the two ranges have one count")) {
                        fold_line_pair(*left, *right, folds);
                    }
                    folded = folded ^ folds.first ^ folds.second ^ folds.third ^ folds.fourth;
                    bench::clobber_memory();
                }
                bench::do_not_optimize(folded);
            });
    }
    return fastest_rate_of_samples(
        sample_bytes, samples, [kind, &room, range_lines, target_start, traversals](std::uint64_t sample) noexcept {
            os::MemoryLine const pattern{sample};
            room = ::fixy::with_mut(std::move(room), [kind, range_lines, target_start, traversals,
                                                      &pattern](auto whole) noexcept {
                // The source range of a copy is the first range_lines lines of
                // sources, and a fill has no source.
                auto [sources, rest] =
                    split_at(std::move(whole), target_start).expect("the room holds the target start");
                ::fixy::View<os::MemoryLine const> const reads = sources.view();
                auto targets = take_window(std::move(rest), 0, range_lines).expect("the room holds the target range");
                for (std::uint64_t traversal = 0; traversal < traversals; ++traversal) {
                    auto read = reads.begin();
                    if (kind == LadderKind::Copy) {
                        for (os::MemoryLine& line : targets) {
                            line = *read;
                            ++read;
                        }
                    } else if (kind == LadderKind::CopyPastCaches) {
                        os::PastCacheStores stores{};
                        for (os::MemoryLine& line : targets) {
                            stores.store(line, *read);
                            ++read;
                        }
                    } else if (kind == LadderKind::Fill) {
                        for (os::MemoryLine& line : targets) {
                            line = pattern;
                        }
                    } else {
                        os::PastCacheStores stores{};
                        for (os::MemoryLine& line : targets) {
                            stores.store(line, pattern);
                        }
                    }
                    bench::clobber_memory();
                }
            });
            bench::do_not_optimize(room);
        });
}

// The chase of the load-to-use latency: kChaseLines lines of 64 bytes, 4 KiB,
// which the cache of level 1 of each core of the bench hosts holds, linked
// in a cycle of a stride of kChaseStride lines, which is prime to the count.
// Each sample takes kChaseSteps steps less the overhead of the pair of reads
// of the TSC (bench::Timer), and the latency is the median step over
// kChaseSamples samples.
constexpr std::size_t kChaseLines = 64;
constexpr std::size_t kChaseStride = 17;
constexpr std::size_t kChaseSteps = 4096;
constexpr std::size_t kChaseSamples = 1024;

CRUCIBLE_I_KNOW_WHAT_IM_DOING("MEASURE[l1-pointer-chase]: a chase of raw addresses in one buffer of the core measures the load-to-use latency of its L1 cache")
// kChaseSteps loads, each from the address that the load before it gave:
// `mov (%rax), %rax` on x86_64, one load-to-use latency of the cache of
// level 1 for each step.  A load of a scaled index, as in a chase of
// indexes, takes one cycle more (AMD 57647), so the chase holds raw
// addresses.  The counter of the loop runs on other ports than the chain.
// The function is hot, as measure_point is.
[[gnu::noinline, gnu::hot]] std::uint64_t chase_steps(std::uint64_t address) noexcept {
    for (std::size_t step = 0; step < kChaseSteps; ++step) {
        address = *__builtin_bit_cast(std::uint64_t const*, address);
    }
    return address;
}

// The median load-to-use latency of the calling thread on its core, in
// thousandths of a cycle of the core, from the clock of the core just after
// the samples.  Each line holds the address of the next line of the cycle in
// each of its words.  Complexity: kChaseSamples times kChaseSteps loads.
[[nodiscard]] Millicycles measure_load_to_use() noexcept {
    ::fixy::HeapArray<os::MemoryLine> lines = ::fixy::mint_heap_array(
        kTest.cap().alloc, ::fixy::HeapCount<os::MemoryLine>::constant<kChaseLines>(), os::MemoryLine{});
    std::uint64_t const first = __builtin_bit_cast(std::uint64_t, ::foundation::core::foreign_first(lines.view()));
    lines = ::fixy::with_mut(std::move(lines), [first](auto run) noexcept {
        std::size_t index = 0;
        for (os::MemoryLine& line : run) {
            std::size_t const next = (index + kChaseStride) % kChaseLines;
            line = os::MemoryLine{first + next * sizeof(os::MemoryLine)};
            ++index;
        }
    });
    std::uint64_t address = first;
    std::uint64_t const overhead = bench::Timer::overhead_cycles();
    ::fixy::HeapArray<double> samples = ::fixy::mint_heap_array_with<double>(
        kTest.cap().alloc, ::fixy::HeapCount<double>::constant<kChaseSamples>(),
        [&address, overhead](std::size_t) noexcept {
            std::uint64_t const started = bench::rdtsc_start();
            address = chase_steps(address);
            std::uint64_t const ended = bench::rdtsc_end();
            std::uint64_t const raw = ended - started;
            return bench::Timer::to_ns(raw > overhead ? raw - overhead : 0) / static_cast<double>(kChaseSteps);
        });
    bench::do_not_optimize(address);
    bench::do_not_optimize(lines);
    bench::Percentiles const pct = bench::Percentiles::compute(samples);
    double const clock = bench::CoreClock::measure_now();
    return Millicycles{
        ::fixy::max(std::uint32_t{1}, ::fixy::saturating_narrow<std::uint32_t>(pct.p50 * clock * 1000.0 + 0.5))};
}
CRUCIBLE_END_I_KNOW_WHAT_IM_DOING

// The access patterns of the ladders, in the order of their enumerators, and
// their names in the lines of the run.
inline constexpr ::fixy::FixedArray<LadderKind, ladder_kind_count> kLadderKinds{
    LadderKind::TwoReads, LadderKind::Copy, LadderKind::CopyPastCaches, LadderKind::Fill, LadderKind::FillPastCaches};
inline constexpr ::fixy::FixedArray<::fixy::TextView, ladder_kind_count> kLadderKindNames{
    "two reads", "copy", "copy past the caches", "fill", "fill past the caches"};

// The fastest rate of a point over its placements (placements_of), from the
// measure of one placement.  Complexity: one measure for each placement.
template <class Measure>
[[nodiscard]] MegabytesPerSecond fastest_of_placements(std::uint64_t set_bytes, std::uint64_t level1_bytes,
                                                       Measure measure) noexcept {
    ::fixy::View<TargetPlacement const> const placements =
        kPlacements.view().window(0, placements_of(set_bytes, level1_bytes)).expect("the placements of a point");
    MegabytesPerSecond fastest{0};
    for (TargetPlacement const placement : placements) {
        MegabytesPerSecond const placed = measure(placement);
        if (fastest.raw() < placed.raw()) fastest = placed;
    }
    return fastest;
}

// The caches of level 1 and 3 of a host whose CPUID names none, for the
// edge point of the L1 and the top of the ladders.
constexpr std::uint64_t kDefaultLevel1Bytes = std::uint64_t{32} << 10;
constexpr std::uint64_t kDefaultLevel3Bytes = std::uint64_t{32} << 20;

// The count of the points of the ladders of a host: from ladder_first_bytes
// to four times its cache of level 3, rounded up to a power of two, and at
// most ladder_most_points.
[[nodiscard]] std::uint32_t ladder_points_of(std::uint64_t level3_bytes) noexcept {
    std::uint64_t const top = 4 * level3_bytes;
    std::uint32_t points = 1;
    while (points < ladder_most_points && RateLadder::set_of_point(points - 1) < top) {
        ++points;
    }
    return points;
}

// The count of the cache points of the ladders of a host: the points whose
// set is at most its cache of level 3, and at most the points.
[[nodiscard]] std::uint32_t cache_points_of(std::uint64_t level3_bytes, std::uint32_t points) noexcept {
    std::uint32_t cache_points = 0;
    while (cache_points < points && RateLadder::set_of_point(cache_points) <= level3_bytes) {
        ++cache_points;
    }
    return cache_points;
}

// The rate of a cache point in bytes for each 1000 cycles of the core, from
// its rate in MB/s and the cycles of the core in one ns: bytes in one us
// over cycles in one ns is bytes for each 1000 cycles.
[[nodiscard]] BytesPerKilocycle cache_rate_of(MegabytesPerSecond rate, double cycles_per_ns) noexcept {
    if (cycles_per_ns <= 0.0) return BytesPerKilocycle{0};
    return BytesPerKilocycle{
        ::fixy::saturating_narrow<std::uint32_t>(static_cast<double>(rate.raw()) / cycles_per_ns + 0.5)};
}

// The CPU time of the calling thread (ThreadCpu) or of each thread of the
// process (ProcessCpu) in nanoseconds, or 0 when the clock does not read.
// The clock counts only the time that a thread ran, so a preemption of a
// thread moves no sample.
template <::fixy::ClockSource_v Source>
[[nodiscard]] std::uint64_t read_cpu_time_ns() noexcept {
    ::fixy::InitLoadCtx const startup{eff::testing::init()};
    auto const clock = ::fixy::time::mint_clock_reader<Source>(startup);
    return clock.read(eff::testing::test().nondet)
        .match([](auto reading) noexcept { return reading.peek(); },
               [](os::Errno) noexcept { return std::uint64_t{0}; });
}

// The CPU time of the host since its start, in the ticks of /proc/stat: the
// busy ticks of all CPUs, and all their ticks, the idle ones too.
struct HostTicks {
    std::uint64_t busy = 0;
    std::uint64_t all = 0;
};

// The columns of the line of all CPUs that count the time of the host: user,
// nice, system, idle, iowait, irq, softirq and steal.  The time of a guest,
// in the columns after them, is part of user.  Idle and iowait are the time
// with no work, as sample_host of utils/assay/loop/history.py counts it.
constexpr std::size_t kHostColumns = 8;
constexpr std::size_t kIdleColumn = 3;
constexpr std::size_t kIowaitColumn = 4;

// A tick of /proc/stat in nanoseconds: USER_HZ is 100 on each platform.
constexpr std::uint64_t kHostTickNs = 10000000;

// The ticks of the line of all CPUs, the first line of the text of
// /proc/stat, or no value for a text with no such line or with a number that
// is missing.  Complexity: linear in the line.
[[nodiscard]] ::fixy::Option<HostTicks> host_ticks_of(::fixy::TextView text) noexcept {
    constexpr ::fixy::TextView kName{"cpu "};
    if (!::fixy::starts_with(text, kName)) return ::fixy::none;
    ::fixy::TextView rest =
        text.prefix_up_to(::fixy::find(text, '\n').value_or(text.size())).suffix_after(kName.size());
    HostTicks ticks{};
    for (std::size_t column = 0; column < kHostColumns; ++column) {
        while (::fixy::starts_with(rest, ::fixy::TextView{" "})) {
            rest = rest.suffix_after(1);
        }
        ::fixy::Option<std::uint64_t> const number = bench::detail::leading_number(rest);
        if (number.is_none()) return ::fixy::none;
        std::uint64_t const read = ::fixy::Option<std::uint64_t>{number}.value_or(0);
        ticks.all += read;
        if (column != kIdleColumn && column != kIowaitColumn) ticks.busy += read;
        rest = rest.suffix_after(::fixy::find(rest, ' ').value_or(rest.size()));
    }
    return ::fixy::Option<HostTicks>::some(ticks);
}

// The use of the CPUs at a moment: the ticks of the host, and the CPU time of
// this process in nanoseconds.
struct HostUse {
    HostTicks host{};
    std::uint64_t own_ns = 0;
};

// The use of the CPUs now, or the end of the process when /proc/stat gives
// no ticks: a calibration with no load of the host cannot tell whether its
// rates of the shared caches are the rates of a quiet host.
[[nodiscard]] HostUse read_host_use() noexcept {
    ::fixy::FixedText<512> text{};
    os::read_file(kTest.cap().io, kTest.cap().block, "/proc/stat", text).expect("a calibration reads /proc/stat");
    return HostUse{.host = host_ticks_of(text.view()).expect("/proc/stat starts with the ticks of all CPUs"),
                   .own_ns = read_cpu_time_ns<::fixy::ClockSource_v::ProcessCpu>()};
}

// The share of the CPU time of the host between two moments that the other
// processes used, in thousandths: the busy ticks less the CPU time of this
// process, over all ticks.  Two moments with no tick between them give no
// value.
[[nodiscard]] ::fixy::Option<HostLoad> load_between(HostUse const& before, HostUse const& after) noexcept {
    std::uint64_t const all = ::fixy::saturating_sub(after.host.all, before.host.all);
    if (all == 0) return ::fixy::none;
    std::uint64_t const own = ::fixy::saturating_sub(after.own_ns, before.own_ns) / kHostTickNs;
    std::uint64_t const others = ::fixy::saturating_sub(::fixy::saturating_sub(after.host.busy, before.host.busy), own);
    std::uint64_t const share = (::fixy::strict_mul(others, std::uint64_t{host_load_most}) + all / 2) / all;
    return ::fixy::Option<HostLoad>::some(
        HostLoad{::fixy::saturating_narrow<std::uint16_t>(::fixy::min(share, std::uint64_t{host_load_most}))});
}

// The test of the load of the host for the check: two planted texts of
// /proc/stat, between which the host was busy for 800 of 1800 ticks and this
// process ran for 80 of them, give a load of 400, and a text with no line of
// all CPUs or with a missing number gives no ticks.  A wrong load ends the
// process.
void check_host_load() noexcept {
    HostUse const before{
        .host = host_ticks_of("cpu  100 0 100 1000 50 0 0 0 7 0\ncpu0 9 9 9 9 9 9 9 9 9 9\n").expect("a whole line"),
        .own_ns = 5 * kHostTickNs};
    HostUse const after{
        .host =
            host_ticks_of("cpu  700 10 200 2000 50 20 10 60 9 0\ncpu0 9 9 9 9 9 9 9 9 9 9\n").expect("a whole line"),
        .own_ns = 85 * kHostTickNs};
    std::uint16_t const load =
        load_between(before, after).map([](HostLoad held) noexcept { return held.raw(); }).value_or(0);
    bool const is_refused = host_ticks_of("cpu  1 2 3\ncpu0 4 5 6 7 8 9\n").is_none()
                         && host_ticks_of("cpu0 1 2 3 4 5 6 7 8\n").is_none() && load_between(after, after).is_none();
    if (load != 400 || !is_refused) {
        ::fixy::fatal("bench_host_calibrate: the planted ticks give a load of {} thousandths and not 400, or a text "
                      "with no whole line of all CPUs gives ticks",
                      load);
    }
    bench::print("bench_host_calibrate: the load of the host is the busy time of the other processes over all time\n");
}

// The ladder of each access pattern of the first core of the run, and the
// load-to-use latency of its cache of level 1, on the calling thread, which
// runs on that core.  Each ladder measures each power of two of the working
// set from 4 KiB to four times the cache of level 3 that CPUID names, with
// the minimal loop of its pattern (measure_point), so the floor of a call
// reads the rate at its own set and no model of the levels.  A cache point
// takes the clock of the core just after its samples (CoreClock::measure_now
// of bench/bench_harness.h), and the ladder holds its rate in bytes for each
// 1000 cycles.  The profile takes the load of the host while the ladders
// ran (HostLoad), because the other processes share the cache of level 3 and
// the memory with the core.  The run prints each ladder in MB/s with the
// clock of each cache point, the time that the ladders took and the load of
// the host.  Complexity: the samples
// of measure_point at each point of each ladder, and the chase.
void measure_core_ladders(HostProfile& profile) noexcept {
    std::uint64_t level1_bytes = kDefaultLevel1Bytes;
    std::uint64_t level3_bytes = kDefaultLevel3Bytes;
#if defined(__x86_64__)
    if (std::uint64_t const read = os::read_cache_bytes(os::CoreCache::Level1Data); read != 0) level1_bytes = read;
    if (std::uint64_t const read = os::read_cache_bytes(os::CoreCache::Level3); read != 0) level3_bytes = read;
#endif
    std::uint32_t const points = ladder_points_of(level3_bytes);
    std::uint32_t const cache_points = cache_points_of(level3_bytes, points);
    std::uint64_t const started_ns = bench::detail::read_monotonic_ns();
    HostUse const started_use = read_host_use();
    double slowest_clock = 1.0e9;
    double fastest_clock = 0.0;
    for (::fixy::Index<ladder_kind_count> const at : ::fixy::IndexRange<ladder_kind_count>{}) {
        RateLadder ladder{.points = points, .cache_points = cache_points};
        bench::print("  ladder {} of one core, from {} bytes in powers of two, MB/s, {} cache points:",
                     kLadderKindNames.at(at), ladder_first_bytes, cache_points);
        for (std::size_t point = 0; point < points; ++point) {
            std::uint64_t const set_bytes = RateLadder::set_of_point(point);
            LadderKind const kind = kLadderKinds.at(at);
            MegabytesPerSecond const rate =
                fastest_of_placements(set_bytes, level1_bytes, [kind, set_bytes](TargetPlacement placement) noexcept {
                    return measure_point(kind, set_bytes, placement);
                });
            bench::print(" {}", rate.raw());
            if (!ladder.is_cache_point(point)) {
                ladder.set_memory_rate(point, rate);
                continue;
            }
            double const clock = bench::CoreClock::measure_now();
            ladder.set_cache_rate(point, cache_rate_of(rate, clock));
            slowest_clock = ::fixy::min(slowest_clock, clock);
            fastest_clock = ::fixy::max(fastest_clock, clock);
        }
        bench::print("\n");
        profile.set_ladder(kLadderKinds.at(at), ladder);
    }
    bench::print("  the ladders took {} ms, and the core ran {} to {} cycles in a ns at the cache points\n",
                 (bench::detail::read_monotonic_ns() - started_ns) / 1000000, ::fixy::Fixed<3>{slowest_clock},
                 ::fixy::Fixed<3>{fastest_clock});
    HostLoad const load =
        load_between(started_use, read_host_use()).expect("the ladders take more than a tick of /proc/stat");
    profile.add_calibration_load(load);
    bench::print("  the other processes used {} % of the CPU time of the host during the ladders\n",
                 ::fixy::Fixed<1>{static_cast<double>(load.raw()) / 10.0});
    Millicycles const latency = measure_load_to_use();
    profile.set_load_to_use(latency);
    bench::print("  load-to-use of the cache of level 1 of one core: {} cycles of the core\n",
                 ::fixy::Fixed<3>{static_cast<double>(latency.raw()) / 1000.0});
}

// The cores of the die of the CPU, or each core when the topology gives the
// CPU no die or its die holds no core of the run.
[[nodiscard]] AffinityMask die_cores_of(Topology const& topology, AffinityMask const& cores,
                                        ::fixy::CpuIndex cpu) noexcept {
    AffinityMask const die = topology.die_of(cpu).match(
        [&topology, &cores](DieSlot slot) noexcept {
            return AffinityLattice::meet(cores, *topology.dies().get(slot.raw()).expect("the die of a slot"));
        },
        []() noexcept { return AffinityMask{}; });
    return die.is_empty() ? cores : die;
}

// The rounds of the futex wake, and the time that the waker waits before each
// wake, so that the waiter sleeps in the kernel.
constexpr std::uint32_t kWakeRounds = 201;
constexpr std::uint64_t kWakeDelayNs = 50000;

// The words of a futex round: the round that the waiter waits for, the round
// that it is ready for, and the time of the wake call.
struct alignas(64) WakeLines {
    ::fixy::futex::FutexWord word{0};
    alignas(64)::fixy::Atomic<std::uint32_t> ready{0};
    alignas(64)::fixy::Atomic<std::uint64_t> stamp_ns{0};
};

// The median latency in nanoseconds from the wake of a futex on one CPU to the
// return of the wait on the other, for a waiter that sleeps in the kernel.
[[nodiscard]] std::uint32_t measure_futex_wake(::fixy::CpuIndex waiter_cpu, ::fixy::CpuIndex waker_cpu) noexcept {
    ::fixy::BgLoadCtx const ctx{eff::testing::bg()};
    WakeLines lines{};
    auto waiter = [&lines, waiter_cpu]() noexcept {
        ::fixy::BgLoadCtx const own{eff::testing::bg()};
        pin_to(waiter_cpu);
        ::fixy::FixedList<std::uint64_t, kWakeRounds> latencies{};
        for (std::uint32_t round = 1; round <= kWakeRounds; ++round) {
            lines.ready.store_release(round);
            while (lines.word.load_acquire() != round) {
                static_cast<void>(::fixy::futex::wait(own, lines.word, round - 1));
            }
            std::uint64_t const woke_ns = bench::detail::read_monotonic_ns();
            std::uint64_t const stamp_ns = lines.stamp_ns.load_acquire();
            static_cast<void>(latencies.append(woke_ns > stamp_ns ? woke_ns - stamp_ns : 0).expect("a round"));
        }
        return median_of(latencies);
    };
    auto waker = [&lines, waker_cpu]() noexcept {
        ::fixy::BgLoadCtx const own{eff::testing::bg()};
        pin_to(waker_cpu);
        for (std::uint32_t round = 1; round <= kWakeRounds; ++round) {
            while (lines.ready.load_acquire() != round) {
                CRUCIBLE_SPIN_PAUSE;
            }
            std::uint64_t const until_ns = bench::detail::read_monotonic_ns() + kWakeDelayNs;
            while (bench::detail::read_monotonic_ns() < until_ns) {
                CRUCIBLE_SPIN_PAUSE;
            }
            lines.stamp_ns.store_release(bench::detail::read_monotonic_ns());
            lines.word.store_release(round);
            static_cast<void>(::fixy::futex::wake_one(own, lines.word));
        }
    };
    auto const results =
        ::fixy::thread::run_joined_raw_probe(ctx, kTest, "the waiter and the waker share the words of a round",
                                             ::fixy::thread::ThreadOptions{}, std::move(waiter), std::move(waker))
            .expect("the waiter and the waker start and join");
    return ::fixy::narrow<std::uint32_t>(results.at(::foundation::core::index<0>())).value_or(0xFFFFFFFF);
}

// The time of one PAUSE (one YIELD on aarch64), in nanoseconds, rounded up.
[[nodiscard]] std::uint32_t measure_pause() noexcept {
    constexpr std::size_t kTurns = 1 << 20;
    std::uint64_t const started_ns = bench::detail::read_monotonic_ns();
    for (std::size_t turn = 0; turn < kTurns; ++turn) {
        CRUCIBLE_SPIN_PAUSE;
    }
    std::uint64_t const elapsed = bench::detail::read_monotonic_ns() - started_ns;
    return ::fixy::narrow<std::uint32_t>((elapsed + kTurns - 1) / kTurns).value_or(0xFFFFFFFF);
}

// The words of the interference: words 0, 8 and 16 sit 0, 64 and 128 bytes
// from the start of one aligned block.
struct alignas(256) InterferenceBlock {
    ::fixy::FixedArray<::fixy::Atomic<std::uint64_t>, 32> words{};
};

// The time of the slower of two threads that each write their own word, the
// second word at the index other.
[[nodiscard]] std::uint64_t measure_pair(::fixy::CpuIndex first, ::fixy::CpuIndex second, std::size_t other) noexcept {
    ::fixy::BgLoadCtx const ctx{eff::testing::bg()};
    InterferenceBlock block{};
    ::fixy::Atomic<std::uint64_t> arrivals{0};
    auto const writer_of = [&block, &arrivals](::fixy::CpuIndex cpu, std::size_t index) noexcept {
        return [&block, &arrivals, cpu, index]() noexcept {
            pin_to(cpu);
            std::uint64_t elapsed = 0;
            block.words.with_element(::fixy::Index<32>::check(index).expect("a word of the block"),
                                     [&arrivals, &elapsed](::fixy::Atomic<std::uint64_t>& word) noexcept {
                                         arrive(arrivals, 2);
                                         std::uint64_t const started_ns = bench::detail::read_monotonic_ns();
                                         for (std::size_t write = 0; write < kInterferenceWrites; ++write) {
                                             word.store_release(word.load_acquire() + 1);
                                         }
                                         elapsed = bench::detail::read_monotonic_ns() - started_ns;
                                     });
            return elapsed;
        };
    };
    auto const results = ::fixy::thread::run_joined_raw_probe(
                             ctx, kTest, "the two writers share the block of their words",
                             ::fixy::thread::ThreadOptions{}, writer_of(first, 0), writer_of(second, other))
                             .expect("the two writers start and join");
    return ::fixy::max(results.at(::foundation::core::index<0>()), results.at(::foundation::core::index<1>()));
}

// The interference size of two cores of one group (the measures).
[[nodiscard]] std::uint32_t measure_interference(::fixy::CpuIndex first, ::fixy::CpuIndex second) noexcept {
    std::uint64_t const near = measure_pair(first, second, 8);
    std::uint64_t const far = measure_pair(first, second, 16);
    return near * 100 > far * 115 ? 128 : 64;
}

// The rounds of the loop of one thread of a co-run on the multiplier, and the
// repeats of each side of a co-run.
constexpr std::size_t kMultiplierRounds = std::size_t{1} << 23;
constexpr std::size_t kCoRunRepeats = 3;

// The CPU time of a loop bound on the multiplier of the core of the CPU:
// eight chains of multiplies with no dependence between them, so the loop
// fills the multiplier, and a second thread on the same core makes the loop
// take about twice the CPU time.
[[nodiscard]] std::uint64_t run_multiplier(::fixy::CpuIndex cpu, ::fixy::Atomic<std::uint64_t>& arrivals,
                                           std::uint64_t target) noexcept {
    pin_to(cpu);
    arrive(arrivals, target);
    std::uint64_t const started_ns = read_cpu_time_ns<::fixy::ClockSource_v::ThreadCpu>();
    ::fixy::FixedArray<std::uint64_t, 8> chains{1, 2, 3, 4, 5, 6, 7, 8};
    for (std::size_t round = 0; round < kMultiplierRounds; ++round) {
        for (::fixy::Index<8> const chain : ::foundation::core::IndexRange<8>{}) {
            chains.set(chain, chains.at(chain) * 6364136223846793005ULL + 1442695040888963407ULL);
        }
    }
    bench::do_not_optimize(chains);
    return read_cpu_time_ns<::fixy::ClockSource_v::ThreadCpu>() - started_ns;
}

// The CPU time of one loop on the multiplier alone, over the CPU time of the
// slower of two loops on the two CPUs at once (CoRunSpeed of
// fixy/os/HostProfile.h).  Each side takes the least of kCoRunRepeats runs,
// so one slow run, such as a run beside an interrupt, moves no answer.
// Complexity: 3 * kCoRunRepeats loops of kMultiplierRounds rounds.
[[nodiscard]] CoRunSpeed measure_co_run(::fixy::CpuIndex first, ::fixy::CpuIndex second) noexcept {
    ::fixy::BgLoadCtx const ctx{eff::testing::bg()};
    std::uint64_t alone_ns = 0;
    std::uint64_t pair_ns = 0;
    for (std::size_t repeat = 0; repeat < kCoRunRepeats; ++repeat) {
        ::fixy::Atomic<std::uint64_t> alone_arrivals{0};
        auto const alone = ::fixy::thread::run_joined_raw_probe(
                               ctx, kTest, "one loop on the multiplier alone", ::fixy::thread::ThreadOptions{},
                               [first, &alone_arrivals]() noexcept { return run_multiplier(first, alone_arrivals, 1); })
                               .expect("the loop starts and joins");
        ::fixy::Atomic<std::uint64_t> pair_arrivals{0};
        auto const pair = ::fixy::thread::run_joined_raw_probe(
                              ctx, kTest, "two loops on the multiplier at once", ::fixy::thread::ThreadOptions{},
                              [first, &pair_arrivals]() noexcept { return run_multiplier(first, pair_arrivals, 2); },
                              [second, &pair_arrivals]() noexcept { return run_multiplier(second, pair_arrivals, 2); })
                              .expect("the two loops start and join");
        std::uint64_t const slower =
            ::fixy::max(pair.at(::foundation::core::index<0>()), pair.at(::foundation::core::index<1>()));
        std::uint64_t const once = alone.at(::foundation::core::index<0>());
        alone_ns = repeat == 0 ? once : ::fixy::min(alone_ns, once);
        pair_ns = repeat == 0 ? slower : ::fixy::min(pair_ns, slower);
    }
    std::uint64_t const permille = pair_ns == 0 ? 0 : alone_ns * 1000 / pair_ns;
    return CoRunSpeed{::fixy::narrow<std::uint32_t>(permille).value_or(0xFFFFFFFF)};
}

// The confidence of the SMT level of one group: the measure of the first CPU
// of the group with a sibling and a CPU of another core in the group, or
// declared when the group has no such CPU.  Complexity: two handoffs and three
// loops on the multiplier, after a walk of the group.
[[nodiscard]] LevelConfidence sample_sibling_level(Topology const& topology, AffinityMask const& group,
                                                   os::OfferedSpinArm plain_word) noexcept {
    for (::fixy::CpuIndex const cpu : group) {
        ::fixy::Option<::fixy::CpuIndex> sibling = AffinityLattice::meet(topology.siblings_of(cpu), group).first();
        ::fixy::Option<::fixy::CpuIndex> core = core_partner_in(topology, group, cpu);
        if (sibling.is_none() || core.is_none()) continue;
        ::fixy::CpuIndex const pair = std::move(sibling).value_or(cpu);
        ::fixy::CpuIndex const other = std::move(core).value_or(cpu);
        SiblingMeasure const measure{
            .pair_handoff = Nanoseconds{measure_handoff(cpu, pair, WaitKind::Pause, plain_word)},
            .core_handoff = Nanoseconds{measure_handoff(cpu, other, WaitKind::Pause, plain_word)},
            .co_run = measure_co_run(cpu, pair),
        };
        LevelConfidence const confidence = sibling_confidence_of(measure);
        bench::print("  sibling pair {} {}: handoff {} ns against {} ns of two cores, co-run {} permille: {}\n",
                     cpu.raw(), pair.raw(), measure.pair_handoff.raw(), measure.core_handoff.raw(),
                     measure.co_run.raw(), confidence_name(confidence));
        return confidence;
    }
    return LevelConfidence::declared;
}

// The confidence of the SMT level of the groups of the run: the one answer of
// the samples of the groups that answer.  Declared, which keeps the kept
// level, when no group answers, and when two groups give two answers, because
// one level of the trust cannot hold both.  Complexity: one sample of each
// group.
[[nodiscard]] LevelConfidence measure_sibling_level(Topology const& topology,
                                                    ::fixy::View<AffinityMask const> groups) noexcept {
    os::OfferedSpinArm const plain_word = os::spin_choice_of_process().word;
    ::fixy::Option<LevelConfidence> answer{};
    bool is_split = false;
    for (AffinityMask const& group : groups) {
        LevelConfidence const sample = sample_sibling_level(topology, group, plain_word);
        if (sample == LevelConfidence::declared) continue;
        is_split = is_split || (answer.is_some() && answer != ::fixy::Option<LevelConfidence>::some(sample));
        answer = ::fixy::Option<LevelConfidence>::some(sample);
    }
    if (is_split) {
        bench::print("  the groups give two answers for the SMT level, so the level keeps its kept confidence\n");
        return LevelConfidence::declared;
    }
    return std::move(answer).value_or(LevelConfidence::declared);
}

// The arm of the profile of a spin arm of the core, or no slot.
[[nodiscard]] ::fixy::Option<WaitArm> profile_arm_of(os::SpinArm arm) noexcept {
    if (arm == os::SpinArm::mwaitx) return ::fixy::Option<WaitArm>::some(WaitArm::Mwaitx);
    if (arm == os::SpinArm::umwait) return ::fixy::Option<WaitArm>::some(WaitArm::Umwait);
    if (arm == os::SpinArm::wfe) return ::fixy::Option<WaitArm>::some(WaitArm::Wfe);
    return ::fixy::none;
}

// Writes the text into the file of the identity under the directory of the
// argument, or reports why it writes nothing.  The directory is a made root of
// a set of the host roots, so the mint of the set makes each missing part of
// its path from / with no follow of a link.
void write_profile(::fixy::TextView directory, HostIdentity const& identity, ::fixy::TextView text) noexcept {
    ::fixy::BgLoadCtx const ctx{eff::testing::bg()};
    ::fixy::Result<::fixy::AbsolutePath, ::fixy::PathTraversalError> path =
        ::fixy::sanitize_absolute_path(::fixy::mint_tagged<::fixy::tags::source::External>(directory));
    if (path.is_err()) {
        bench::print("  the directory is no absolute path, so the run writes no profile\n");
        return;
    }
    ::fixy::AbsolutePath const root = std::move(path).expect("the test above found a path");
    ::fixy::FixedText<32> const name = profile_file_name(identity);
    os::PathText<64> leaf{};
    leaf.append(name.view()).expect("a name fits 64 characters");
    using DurableRootKey = ::fixy::fs::RootKey<::fixy::fs::durable_directory_rights>;
    ::fixy::fs::RootPlan plan{};
    ::fixy::Result<DurableRootKey, os::Errno> planned = plan.add_made<::fixy::fs::durable_directory_rights>(root);
    if (planned.is_err()) {
        bench::print("  the directory does not fit the plan of a root set, so the run writes no profile\n");
        return;
    }
    DurableRootKey const key = std::move(planned).expect("the test above found a key");
    // The commit links the profile beneath the proc root of the set when the
    // kernel refuses the descriptor of its file.
    os::RootSet const roots = ::fixy::fs::mint_root_set(::fixy::InitLoadCtx{eff::testing::init()}, plan);
    ::fixy::fs::ProcRoot const proc =
        ::fixy::fs::open_proc_root(ctx, roots.ref()).expect("the set of the host roots holds the proc root");
    using DurableRoot = ::fixy::fs::RootHandle<::fixy::fs::durable_directory_rights>;
    auto const write_beneath = [&ctx, &proc, &leaf, text](DurableRoot handle) noexcept {
        return ::fixy::fs::replace_file_at<::fixy::fs::atomicity::Rename>(ctx, proc.ref(), handle.ref(), leaf.c_text(),
                                                                          text)
            .is_ok();
    };
    bool const is_written = ::fixy::fs::open_root<::fixy::fs::durable_directory_rights>(ctx, roots.ref(), key)
                                .match(write_beneath, [](os::Errno) noexcept { return false; });
    bench::print("  the profile {} {}\n", name.view(),
                 is_written ? ::fixy::TextView{"is written"} : ::fixy::TextView{"is not written"});
}

// Prints the load of the host at a moment of the run, as /proc/loadavg gives
// it, so a reader can judge the measures of a busy host.
void print_host_load(::fixy::TextView moment) noexcept {
    ::fixy::FixedText<128> text{};
    if (os::read_file(kTest.cap().io, kTest.cap().block, "/proc/loadavg", text).is_err()) {
        bench::print("  the load of the host at the {} does not read\n", moment);
        return;
    }
    ::fixy::TextView line = text.view();
    while (line.size() > 0 && ::fixy::ends_with(line, "\n")) {
        line = line.prefix_up_to(line.size() - 1);
    }
    bench::print("  the load of the host at the {}: {}\n", moment, line);
}

// The directory of the profile of the run: the first argument, else the
// reserved argument --crucible-host-profile-directory of loop bench
// (host_profiles_of_run of bench/bench_harness.h), else no directory.
[[nodiscard]] ::fixy::Option<ProfileDirectory> profile_directory_of_run() noexcept {
    return ::fixy::os::args().get(1).match(
        [](::fixy::CText argument) noexcept -> ::fixy::Option<ProfileDirectory> {
            ProfileDirectory directory{};
            if (directory.append(argument.view()).is_err()) return ::fixy::none;
            return ::fixy::Option<ProfileDirectory>::some(directory);
        },
        []() noexcept { return bench::host_profiles_of_run(); });
}

// The kept profile of the identity in the directory, or the defaults of the
// facts of the topology for no directory, no file, or a file of another
// identity or version.  Complexity: one read of a file and its parse.
[[nodiscard]] HostProfile kept_profile_in(::fixy::Option<ProfileDirectory> const& directory, Topology const& topology,
                                          HostIdentity const& identity) noexcept {
    return directory.match(
        [&topology, &identity](ProfileDirectory const& kept) noexcept {
            ::fixy::FixedText<32> const name = profile_file_name(identity);
            ProfileDirectory path = kept;
            path.append(::fixy::TextView{"/"}).expect("a directory and a name fit a path");
            path.append(name.view()).expect("a directory and a name fit a path");
            return os::mint_absolute_path_text(path).match(
                [&topology, &identity](auto absolute) noexcept {
                    return load_host_profile(kTest.cap().io, kTest.cap().block, kTest.cap().alloc, absolute.c_text(),
                                             topology, identity);
                },
                [&topology, &identity](os::Errno) noexcept {
                    return HostProfile::defaults_of(kTest.cap().alloc, topology, identity);
                });
        },
        [&topology, &identity]() noexcept { return HostProfile::defaults_of(kTest.cap().alloc, topology, identity); });
}

// The levels of the trust of the kept profile, when that trust covered the
// same CPUs as this run, else the declaration of a trusted SMT level.  A
// measure of other CPUs does not fold into this run, because a trust speaks
// only for the CPUs that it covered.
[[nodiscard]] LevelTrust kept_levels_of(HostProfile const& kept, AffinityMask const& covered) noexcept {
    LevelTrust const declared = LevelTrust::of_declaration(SmtDeclaration::trusted);
    return kept.trust().match(
        [&covered, declared](MeasuredTrust measured) noexcept {
            return measured.covered == covered ? measured.levels : declared;
        },
        [declared]() noexcept { return declared; });
}

// The ladders of the run take the faster rate of the kept profile at each
// point (HostProfile::keep_faster_ladders), and the line of the count of the
// points that took a kept rate.  A run on a busier host, or at a slower clock
// of the core, then keeps the rate of a quieter run, so a floor of a call
// from a ladder stays a lower bound.
void keep_faster_ladders(HostProfile& profile, HostProfile const& kept) noexcept {
    std::size_t const taken = profile.keep_faster_ladders(kept);
    bench::print("  the ladders keep the faster rate of the kept profile at {} points\n", taken);
}

// The test of the edge point of the L1 for the check: the point at two
// times the L1 takes each placement and keeps the fastest, and each other
// point takes the first placement only.  The measure of the test gives a
// fixed rate for each placement and counts its calls.  A wrong count or
// rate ends the process.
void check_placements() noexcept {
    constexpr ::fixy::FixedArray<std::uint32_t, kPlacementCount> kRates{100, 400, 200, 300};
    constexpr std::uint64_t kLevel1Bytes = std::uint64_t{32} << 10;
    std::size_t calls = 0;
    auto const measure = [&calls, &kRates](TargetPlacement placement) noexcept {
        ++calls;
        return MegabytesPerSecond{kRates.at(::fixy::Index<kPlacementCount>::check(static_cast<std::size_t>(placement))
                                                .expect("a placement of the enumeration"))};
    };
    MegabytesPerSecond const edge = fastest_of_placements(2 * kLevel1Bytes, kLevel1Bytes, measure);
    std::size_t const edge_calls = calls;
    calls = 0;
    MegabytesPerSecond const inside = fastest_of_placements(kLevel1Bytes, kLevel1Bytes, measure);
    std::size_t const inside_calls = calls;
    if (edge != MegabytesPerSecond{400} || edge_calls != kPlacementCount || inside != MegabytesPerSecond{100}
        || inside_calls != 1) {
        ::fixy::fatal("bench_host_calibrate: the edge point of the L1 gives {} MB/s in {} measures and a point in the "
                      "L1 {} MB/s in {}, not 400 in {} and 100 in 1",
                      edge.raw(), edge_calls, inside.raw(), inside_calls, kPlacementCount);
    }
    bench::print("bench_host_calibrate: the edge point of the L1 keeps the fastest of {} placements, and a point in "
                 "the L1 takes one\n",
                 kPlacementCount);
}

// True when the first argument is check: the run tests its arithmetic and
// measures nothing.
[[nodiscard]] bool is_check_run() noexcept {
    return ::fixy::os::args().get(1).match(
        [](::fixy::CText argument) noexcept { return argument.view() == ::fixy::TextView{"check"}; },
        []() noexcept { return false; });
}

}  // namespace

int main() {
    if (is_check_run()) {
        check_placements();
        check_host_load();
        return 0;
    }
    bench::elevate_priority();
    ::fixy::InitLoadCtx const init{eff::testing::init()};
    Topology const topology = Topology::load(init);
    ::fixy::FixedText<64> const kernel = read_kernel_release(kTest.cap().io, kTest.cap().block);
    HostIdentity const identity = host_identity_of(topology, kernel.view());
    AffinityMask const allowed = ::fixy::sched::read_affinity(init, bench::detail::affinity_read_key)
                                     .map([&topology](AffinityMask mask) noexcept {
                                         return AffinityLattice::meet(mask, topology.online_cpus());
                                     })
                                     .value_or(topology.online_cpus());
    ::fixy::HeapArray<AffinityMask> const groups = groups_of(topology, allowed);
    HostProfile profile = HostProfile::measured_of(kTest.cap().alloc, identity, groups.view());
    std::size_t const count = groups.size();
    bench::print("host profile: {} groups, kernel {}\n", count, kernel.view());
    print_host_load(::fixy::TextView{"start"});

    os::OfferedSpinArm const plain_word = os::spin_choice_of_process().word;
    for (std::uint16_t from = 0; from < count; ++from) {
        AffinityMask const& from_group = *groups.view().get(from).expect("a group of the count");
        ::fixy::CpuIndex const from_cpu = from_group.first().expect("a group holds a CPU");
        for (std::uint16_t to = 0; to < count; ++to) {
            AffinityMask const& to_group = *groups.view().get(to).expect("a group of the count");
            ::fixy::Option<::fixy::CpuIndex> const to_cpu =
                from == to ? partner_in(topology, to_group, from_cpu) : to_group.first();
            std::uint32_t const latency = to_cpu.match(
                [from_cpu, plain_word](::fixy::CpuIndex cpu) noexcept {
                    return measure_handoff(from_cpu, cpu, WaitKind::Pause, plain_word);
                },
                []() noexcept { return std::uint32_t{0}; });
            profile.set_handoff(ProfileGroup{from}, ProfileGroup{to}, Nanoseconds{latency});
        }
        bench::print("  handoff row {} done\n", from);
    }

    AffinityMask const cores = one_cpu_of_each_free_core(topology, allowed, AffinityMask{});
    ::fixy::CpuIndex const first_core = cores.first().expect("the host has a CPU");
    profile.set_bandwidth(
        BandwidthScope::Core,
        measure_scope(::fixy::TextView{"core"},
                      ::foundation::algebra::lattices::mask_of_cpu(first_core).value_or(AffinityMask{}), 1));
    profile.set_bandwidth(BandwidthScope::Die, measure_scope(::fixy::TextView{"die"},
                                                             die_cores_of(topology, cores, first_core), kDieThreads));
    AffinityMask const node = AffinityLattice::meet(
        cores, topology.cores_on_node(topology.numa_node_of_cpu(first_core).value_or(NumaNodeId::constant<0>())));
    profile.set_bandwidth(BandwidthScope::Node,
                          measure_scope(::fixy::TextView{"node"}, node.is_empty() ? cores : node, kNodeThreads));
    pin_to(first_core);
    measure_core_ladders(profile);

    AffinityMask const& first_group = *groups.view().get(0).expect("the profile holds a group");
    ::fixy::Option<::fixy::CpuIndex> const partner = partner_in(topology, first_group, first_core);
    pin_to(first_core);
    profile.set_wait_turn(WaitArm::Pause, Nanoseconds{::fixy::max(std::uint32_t{1}, measure_pause())});
    constexpr ::fixy::FixedArray<os::SpinArm, 3> kWordArms{os::SpinArm::mwaitx, os::SpinArm::umwait, os::SpinArm::wfe};
    for (::fixy::CpuIndex const other : partner) {
        for (os::SpinArm const arm : kWordArms) {
            for (WaitArm const slot : profile_arm_of(arm)) {
                os::offered_spin_arm(arm).match(
                    [&profile, first_core, other, slot](os::OfferedSpinArm offered) noexcept {
                        std::uint32_t const latency = measure_handoff(first_core, other, WaitKind::Arm, offered);
                        profile.set_wait_turn(slot, Nanoseconds{::fixy::max(std::uint32_t{1}, latency)});
                    },
                    []() noexcept {});
            }
        }
        profile.set_interference_bytes(measure_interference(first_core, other));
        profile.set_futex_wake(Nanoseconds{::fixy::max(std::uint32_t{1}, measure_futex_wake(first_core, other))});
    }

    // The kept profile of the host: each ladder keeps its faster rates
    // (keep_faster_ladders), the measures of the SMT level and of the L3
    // group level fold into its trust (the drift), and the trust covers the
    // CPUs of the groups of the run (the coverage).
    AffinityMask covered{};
    for (AffinityMask const& group : groups.view()) {
        covered = AffinityLattice::join(covered, group);
    }
    ::fixy::Option<ProfileDirectory> const directory = profile_directory_of_run();
    HostProfile const kept_profile = kept_profile_in(directory, topology, identity);
    keep_faster_ladders(profile, kept_profile);
    LevelTrust const levels = kept_levels_of(kept_profile, covered)
                                  .observe(TopologyLevel::l3_group, group_confidence_of(profile))
                                  .observe(TopologyLevel::sibling, measure_sibling_level(topology, groups.view()));
    profile.set_trust(MeasuredTrust{.levels = levels, .covered = covered});

    ::foundation::core::HeapText const text =
        format_host_profile(kTest.cap().alloc, profile).expect("the profile of the host fits its capacity");
    print_host_load(::fixy::TextView{"end"});
    bench::print("{}", text.view());
    directory.match(
        [&identity, &text](ProfileDirectory const& kept) noexcept {
            write_profile(kept.c_text().view(), identity, text.view());
        },
        []() noexcept { bench::print("  the run has no directory of the profiles, so it writes no profile\n"); });
    return 0;
}
