// Bench of the tree barrier of fixy/concurrent/Barrier.h against a barrier
// of one central counter.
//
// Rows
//   Each row runs N threads through kEpisodes episodes of one barrier, and
//   the main thread is one of them.  A sample is the time of one episode on
//   the main thread: from its exit of the episode before to its exit of this
//   one.  So a sample holds the arrival of each thread and the release of
//   each one.  Each line gives the p50, the p99 and the most time of the
//   samples in nanoseconds.
//     tree     the tree barrier, with the threads of eight slots in one group,
//              as a pool puts the workers of one L3 group
//     central  one counter that each thread adds to, and one generation word
//              that the last arrival stores and each thread waits on
//   Each wait spins: the threads run on cores of their own.
//
// Places
//   Thread k runs on the CPU of slot k of the spread of the run (the spread
//   of a run of bench/bench_harness.h).  The main thread is slot 0.
//
// Commands
//   The rows of 2 and 4 threads on a claim of 5 cores:
//       python3 utils/bin/loop bench bench_barrier
//   The rows of other counts, after the program name, on a claim of as many
//   cores as the largest count:
//       python3 utils/bin/loop bench --cores 16 --command -- build-bench/bench/bench_barrier 2 4 8 16
//   With no claim, the bench marks the rows as noisy.

#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/concurrent/Barrier.h>
#include <fixy/os/Args.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/Transfer.h>
#include <foundation/core/Atomic.h>
#include <foundation/effects/Ctx.h>

#include <cstdint>

#include "bench_harness.h"

namespace {

namespace eff = ::foundation::effects;
namespace cc = ::fixy::concurrent;

using RowCtx =
    eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Alloc, eff::Effect::Block, eff::Effect::Nondet>>;

constexpr std::size_t kMostThreads = 512;
constexpr std::size_t kSamples = 4000;
constexpr std::size_t kWarmup = 200;
constexpr std::size_t kEpisodes = kWarmup + kSamples;
constexpr std::size_t kMostRows = 16;
// The threads of one group of the tree barrier.
constexpr std::uint32_t kGroupThreads = 8;

using Tree = cc::TreeBarrier<cc::Spin, kMostThreads>;
using Samples = ::fixy::FixedList<std::uint64_t, kSamples>;
using ThreadCount = ::fixy::Id<struct ThreadCountTag, std::uint32_t>;

// The form of the barrier of a row.
enum class Form : std::uint8_t {
    tree,
    central,
};

// The barrier of one central counter: the count of the arrivals of the
// episode, and the generation word that the last arrival stores.
struct alignas(64) CentralCount {
    ::fixy::Atomic<std::uint32_t> arrived{0};
};
struct alignas(64) CentralGeneration {
    ::fixy::Atomic<std::uint32_t> generation{0};
};
// Each part is atomic or const, so the threads of a row share it
// (foundation/Transfer.h).
struct[[= ::foundation::transfer::synchronized{}]] Central {
    CentralCount count{};
    CentralGeneration release{};
    std::uint32_t const threads;

    // Arrives, and waits until each thread arrived in the episode.
    void arrive_and_wait() noexcept {
        std::uint32_t const generation = release.generation.load_acquire();
        if (count.arrived.fetch_add_acq_rel(1) + 1 == threads) {
            count.arrived.store_release(0);
            release.generation.store_release(generation + 1);
            return;
        }
        while (release.generation.load_acquire() == generation)
            CRUCIBLE_SPIN_PAUSE;
    }
};

// The value of rank in the samples: the value with at most rank samples
// below it and more than rank samples at or below it.  Complexity: O(n^2) for
// the n samples.
[[nodiscard]] std::uint64_t value_of_rank(::fixy::View<std::uint64_t const> samples, std::size_t rank) noexcept {
    for (std::uint64_t const value : samples) {
        std::size_t below = 0;
        std::size_t at_or_below = 0;
        for (std::uint64_t const other : samples) {
            below += other < value ? 1 : 0;
            at_or_below += other <= value ? 1 : 0;
        }
        if (below <= rank && at_or_below > rank) return value;
    }
    return 0;
}

// The sizes of the groups of a tree of count threads: kGroupThreads in each
// group, and the rest in the last one.
[[nodiscard]] ::fixy::FixedList<std::uint32_t, kMostThreads> groups_of(ThreadCount count) noexcept {
    ::fixy::FixedList<std::uint32_t, kMostThreads> sizes{};
    for (std::uint32_t first = 0; first < count.raw(); first += kGroupThreads) {
        std::uint32_t const rest = count.raw() - first;
        static_cast<void>(sizes.append(rest < kGroupThreads ? rest : kGroupThreads).expect("a group of the row"));
    }
    return sizes;
}

// One row of the tree barrier: count threads, and the samples of slot 0.
[[nodiscard]] Samples run_tree(ThreadCount count, bench::Spread const& spread) noexcept {
    ::fixy::FixedList<std::uint32_t, kMostThreads> const sizes = groups_of(count);
    auto boxed = ::fixy::mint_box<Tree>(eff::testing::test().alloc, sizes.view());
    Samples samples{};
    boxed = ::fixy::with_mut(std::move(boxed), [count, &spread, &samples](Tree& tree) noexcept {
        auto const worker = [&tree, spread](::fixy::thread::BesideIndex index) noexcept {
            std::uint32_t const slot = index.raw() + 1;
            bench::pin_calling_thread_to(spread.of_slot(bench::ThreadSlot{slot}).expect("a slot of the row"))
                .expect("the pin of a thread to the CPU of its slot");
            auto seat = tree.claim_seat(cc::BarrierSlot{slot}).expect("each slot has one seat");
            RowCtx const ctx{eff::testing::bg()};
            for (std::size_t episode = 0; episode < kEpisodes; ++episode)
                seat.arrive_and_wait(ctx);
        };
        auto const main_slot = [&tree, &samples]() noexcept {
            auto seat = tree.claim_seat(cc::BarrierSlot{0}).expect("slot 0 has one seat");
            RowCtx const ctx{eff::testing::bg()};
            std::uint64_t before = bench::detail::read_monotonic_ns();
            for (std::size_t episode = 0; episode < kEpisodes; ++episode) {
                seat.arrive_and_wait(ctx);
                std::uint64_t const after = bench::detail::read_monotonic_ns();
                if (episode >= kWarmup) static_cast<void>(samples.append(after - before).expect("a sample"));
                before = after;
            }
        };
        ::fixy::thread::run_beside_each(RowCtx{eff::testing::bg()}, ::fixy::thread::ThreadOptions{},
                                        ::fixy::thread::BesideCount<kMostThreads>::check(count.raw() - 1)
                                            .expect("a row has at most kMostThreads threads"),
                                        worker, main_slot)
            .expect("the bench starts the threads of the row");
    });
    return samples;
}

// One row of the central barrier: count threads, and the samples of slot 0.
[[nodiscard]] Samples run_central(ThreadCount count, bench::Spread const& spread) noexcept {
    Central central{.threads = count.raw()};
    Samples samples{};
    auto const worker = [&central, spread](::fixy::thread::BesideIndex index) noexcept {
        bench::pin_calling_thread_to(spread.of_slot(bench::ThreadSlot{index.raw() + 1}).expect("a slot of the row"))
            .expect("the pin of a thread to the CPU of its slot");
        for (std::size_t episode = 0; episode < kEpisodes; ++episode)
            central.arrive_and_wait();
    };
    auto const main_slot = [&central, &samples]() noexcept {
        std::uint64_t before = bench::detail::read_monotonic_ns();
        for (std::size_t episode = 0; episode < kEpisodes; ++episode) {
            central.arrive_and_wait();
            std::uint64_t const after = bench::detail::read_monotonic_ns();
            if (episode >= kWarmup) static_cast<void>(samples.append(after - before).expect("a sample"));
            before = after;
        }
    };
    ::fixy::thread::run_beside_each(RowCtx{eff::testing::bg()}, ::fixy::thread::ThreadOptions{},
                                    ::fixy::thread::BesideCount<kMostThreads>::check(count.raw() - 1)
                                        .expect("a row has at most kMostThreads threads"),
                                    worker, main_slot)
        .expect("the bench starts the threads of the row");
    return samples;
}

// Prints one row.
void print_row(ThreadCount count, Form form, Samples const& samples) noexcept {
    ::fixy::View<std::uint64_t const> const view = samples.view();
    std::size_t const size = view.size();
    bench::print("barrier {} threads {}  p50={} ns  p99={} ns  max={} ns  episodes={}\n", std::uint64_t{count.raw()},
                 form == Form::tree ? ::fixy::TextView{"tree   "} : ::fixy::TextView{"central"},
                 value_of_rank(view, size / 2), value_of_rank(view, size * 99 / 100), value_of_rank(view, size - 1),
                 std::uint64_t{size});
}

// The counts of threads of the rows: each count after the program name, or 2
// and 4 when they fit the slots of the spread.
[[nodiscard]] ::fixy::FixedList<ThreadCount, kMostRows> counts_of(::fixy::os::Args const& arguments,
                                                                  bench::Spread const& spread) noexcept {
    ::fixy::FixedList<ThreadCount, kMostRows> counts{};
    std::size_t const most = spread.count();
    bool is_program = true;
    for (::fixy::CText const argument : arguments) {
        if (is_program) {
            is_program = false;
            continue;
        }
        std::uint32_t const count =
            ::fixy::parse<std::uint32_t>(argument.view())
                .match([](std::uint32_t parsed) noexcept { return parsed; },
                       [&argument](::fixy::ParseError) noexcept -> std::uint32_t {
                           ::fixy::fatal("the argument '{}' is not a count of threads", argument.view());
                       });
        if (count < 2 || count > most || count > kMostThreads) {
            ::fixy::fatal("a row of {} threads needs 2 threads or more and at most the {} slots of the run", count,
                          most);
        }
        static_cast<void>(counts.append(ThreadCount{count}).expect("a run has at most kMostRows rows"));
    }
    if (counts.size() == 0) {
        for (std::uint32_t const count : ::fixy::FixedArray<std::uint32_t, 2>{2u, 4u}) {
            if (count <= most) static_cast<void>(counts.append(ThreadCount{count}).expect("two rows fit"));
        }
    }
    return counts;
}

}  // namespace

int main() {
    bench::Spread const spread = bench::Spread::of_calling_thread();
    if (spread.source() != bench::SpreadSource::Claim) {
        bench::print("  no claimed core: other work can use the CPUs of the threads, so each row is noisy\n");
    }
    bench::pin_calling_thread_to(spread.of_slot(bench::kMeasuringSlot).expect("the slot of the main thread"))
        .expect("the pin of the main thread to slot 0");
    ::fixy::FixedList<ThreadCount, kMostRows> const counts = counts_of(::fixy::os::args(), spread);
    for (ThreadCount const count : counts) {
        print_row(count, Form::tree, run_tree(count, spread));
        print_row(count, Form::central, run_central(count, spread));
    }
    return 0;
}
