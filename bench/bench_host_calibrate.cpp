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
//   no profile.  It prints the load of the
//   host at its start and at its end, so a reader can judge the measures of a
//   busy host.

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
#include <foundation/algebra/lattices/AffinityLattice.h>
#include <foundation/core/Atomic.h>
#include <foundation/core/Region.h>
#include <foundation/effects/Ctx.h>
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
    eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg>> const ctx{eff::testing::bg()};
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

// The CPU time of the calling thread in nanoseconds (CLOCK_THREAD_CPUTIME_ID),
// or 0 when the clock does not read.  The clock counts only the time that the
// thread ran, so a preemption of the thread moves no sample.
[[nodiscard]] std::uint64_t read_thread_cpu_ns() noexcept {
    ::fixy::InitLoadCtx const startup{eff::testing::init()};
    auto const clock = ::fixy::time::mint_clock_reader<::fixy::ClockSource_v::ThreadCpu>(startup);
    return clock.read(eff::testing::test().nondet)
        .match([](auto reading) noexcept { return reading.peek(); },
               [](os::Errno) noexcept { return std::uint64_t{0}; });
}

// The CPU time of a loop bound on the multiplier of the core of the CPU:
// eight chains of multiplies with no dependence between them, so the loop
// fills the multiplier, and a second thread on the same core makes the loop
// take about twice the CPU time.
[[nodiscard]] std::uint64_t run_multiplier(::fixy::CpuIndex cpu, ::fixy::Atomic<std::uint64_t>& arrivals,
                                           std::uint64_t target) noexcept {
    pin_to(cpu);
    arrive(arrivals, target);
    std::uint64_t const started_ns = read_thread_cpu_ns();
    ::fixy::FixedArray<std::uint64_t, 8> chains{1, 2, 3, 4, 5, 6, 7, 8};
    for (std::size_t round = 0; round < kMultiplierRounds; ++round) {
        for (::fixy::Index<8> const chain : ::foundation::core::IndexRange<8>{}) {
            chains.set(chain, chains.at(chain) * 6364136223846793005ULL + 1442695040888963407ULL);
        }
    }
    bench::do_not_optimize(chains);
    return read_thread_cpu_ns() - started_ns;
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

// The levels of the trust of the kept profile of the identity in the
// directory, when that trust covered the same CPUs as this run, else the
// declaration of a trusted SMT level.  A measure of other CPUs does not fold
// into this run, because a trust speaks only for the CPUs that it covered.
// Complexity: one read of a file and its parse.
[[nodiscard]] LevelTrust kept_levels_in(::fixy::Option<ProfileDirectory> const& directory, Topology const& topology,
                                        HostIdentity const& identity, AffinityMask const& covered) noexcept {
    LevelTrust const declared = LevelTrust::of_declaration(SmtDeclaration::trusted);
    return directory.match(
        [&topology, &identity, &covered, declared](ProfileDirectory const& kept) noexcept {
            ::fixy::FixedText<32> const name = profile_file_name(identity);
            ProfileDirectory path = kept;
            path.append(::fixy::TextView{"/"}).expect("a directory and a name fit a path");
            path.append(name.view()).expect("a directory and a name fit a path");
            return os::mint_absolute_path_text(path).match(
                [&topology, &identity, &covered, declared](auto absolute) noexcept {
                    HostProfile const kept_profile = load_host_profile(
                        kTest.cap().io, kTest.cap().block, kTest.cap().alloc, absolute.c_text(), topology, identity);
                    return kept_profile.trust().match(
                        [&covered, declared](MeasuredTrust measured) noexcept {
                            return measured.covered == covered ? measured.levels : declared;
                        },
                        [declared]() noexcept { return declared; });
                },
                [declared](os::Errno) noexcept { return declared; });
        },
        [declared]() noexcept { return declared; });
}

}  // namespace

int main() {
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

    // The trust: the measures of the SMT level and of the L3 group level fold
    // into the trust of the kept profile of the host (the drift), and the
    // trust covers the CPUs of the groups of the run (the coverage).
    AffinityMask covered{};
    for (AffinityMask const& group : groups.view()) {
        covered = AffinityLattice::join(covered, group);
    }
    ::fixy::Option<ProfileDirectory> const directory = profile_directory_of_run();
    LevelTrust const levels = kept_levels_in(directory, topology, identity, covered)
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
