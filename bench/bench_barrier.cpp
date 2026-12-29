// Bench of the two forms of a barrier of fixy/concurrent/Barrier.h: the tree
// barrier and the barrier of one central counter.
//
// Rows
//   Each row runs N threads through kEpisodes episodes of a barrier for each
//   line of the walk (the line of a barrier), and the main thread is one of
//   them.  A sample is the time of one episode on
//   the main thread: from its exit of the episode before to its exit of this
//   one.  So a sample holds the arrival of each thread and the release of
//   each one.  Each line gives the p50, the p99 and the most time of the
//   samples in nanoseconds, and each row is a report of the harness
//   (bench::report_of_samples).
//     tree     the tree barrier, with the threads of eight slots in one group,
//              as a pool puts the workers of one L3 group
//     central  CentralBarrier: one counter that each thread adds to, and one
//              release word that the last arrival stores and each thread
//              waits on
//   Each wait spins: the threads run on cores of their own.
//
// Places
//   Thread k runs on the CPU of slot k of the spread of the run (the spread
//   of a run of bench/bench_harness.h).  The main thread is slot 0.
//
// Line of a barrier
//   The line of the object moves a row by up to 20 ns at the p50 and by 10 to 50
//   ns at the p99, with a period of 8 lines.  The address of a line picks its
//   slice of the L3 cache, and the slices have different distances to the cores
//   of the threads.  So a compare of two versions needs both objects at the same
//   lines.  A mint builds its barrier in a frame, whose line changes from run to
//   run.  So each row walks its barrier over the 8 lines of the period, and it
//   takes the same count of samples at each line.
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
#include <fixy/Predicates.h>
#include <fixy/concurrent/Barrier.h>
#include <fixy/os/Args.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/Platform.h>
#include <foundation/effects/Ctx.h>

#include <cstdint>
#include <utility>

#include "bench_harness.h"

namespace {

namespace eff = ::foundation::effects;
namespace cc = ::fixy::concurrent;

using RowCtx =
    eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::Alloc, eff::Effect::Block, eff::Effect::Nondet>>;

constexpr std::size_t kMostThreads = 512;
// The lines of 64 bytes in one period of the walk (the line of a barrier).
constexpr std::size_t kLines = 8;
constexpr std::size_t kSamples = 4000;
constexpr std::size_t kWarmup = 200;
constexpr std::size_t kEpisodes = kWarmup + kSamples / kLines;
constexpr std::size_t kMostRows = 16;
// The threads of one group of the tree barrier.
constexpr std::uint32_t kGroupThreads = 8;

using Samples = ::fixy::FixedList<std::uint64_t, kSamples>;
using ThreadCount = ::fixy::Id<struct ThreadCountTag, std::uint32_t>;

// The form of the barrier of a row.
enum class Form : std::uint8_t {
    tree,
    central,
};

// The reports of the two forms of each row.
using RowReports = ::fixy::FixedList<bench::Report, 2 * kMostRows>;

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

// The policy of each wait of the bench.  An episode takes some microseconds, so a
// wait ends in its spin while each thread keeps its core.
using cc::operator""_ms;
using LongSpin = cc::SpinFor<1_ms>;

// Runs the body in the scope of a barrier of the form Kind, with the sizes of its
// groups, and gives the value of the body.
template <Form Kind, class Body>
[[nodiscard]] bool with_barrier(::fixy::View<std::uint32_t const> sizes, Body const& body) noexcept {
    if constexpr (Kind == Form::tree) {
        return cc::mint_tree_barrier<LongSpin, kMostThreads>(sizes, body);
    } else {
        return cc::mint_central_barrier<LongSpin, kMostThreads>(sizes, body);
    }
}

// The episodes of one barrier of the form Kind with count threads.  It adds the
// samples of slot 0, and it tells whether the barrier stands at the first line of
// the period.
template <Form Kind>
[[nodiscard]] CRUCIBLE_NOINLINE bool sample_form(ThreadCount count, bench::Spread const& spread,
                                                 Samples& samples) noexcept {
    ::fixy::FixedList<std::uint32_t, kMostThreads> const sizes = groups_of(count);
    RowCtx const ctx{eff::testing::bg()};
    return with_barrier<Kind>(sizes.view(), [&ctx, &spread, &samples](auto& barrier, auto seats) noexcept -> bool {
        auto worker = [spread](::fixy::thread::BesideIndex, auto seat, auto const& own_ctx) noexcept {
            bench::ThreadSlot const slot{seat.slot().raw()};
            bench::pin_calling_thread_to(spread.of_slot(slot).expect("a slot of the row"))
                .expect("the pin of a thread to the CPU of its slot");
            for (std::size_t episode = 0; episode < kEpisodes; ++episode)
                seat.arrive_and_wait(own_ctx);
            return std::move(seat).arrive_and_end(own_ctx);
        };
        // Each seat but the first one goes to a thread, in a list of its own, and the
        // main thread takes the seat of slot 0.  A seat counts as a loan of the list
        // that it left, so that list stays in place until the threads ended.
        decltype(seats) thread_seats{};
        while (seats.size() > 1) {
            static_cast<void>(thread_seats.append(seats.take_last().expect("the list holds a seat for each thread"))
                                  .expect("the threads have fewer seats than the row"));
        }
        auto main_slot = [&ctx, &samples, seat = seats.take_last().expect("slot 0 has one seat")]() mutable noexcept {
            std::uint64_t before = bench::detail::read_monotonic_ns();
            for (std::size_t episode = 0; episode < kEpisodes; ++episode) {
                seat.arrive_and_wait(ctx);
                std::uint64_t const after = bench::detail::read_monotonic_ns();
                if (episode >= kWarmup) static_cast<void>(samples.append(after - before).expect("a sample"));
                before = after;
            }
            // The last episode ends the seat of each slot, and it gives no sample.
            static_cast<void>(std::move(seat).arrive_and_end(ctx));
        };
        ::fixy::thread::run_beside_rights(ctx, ::fixy::thread::ThreadOptions{}, std::move(thread_seats), worker,
                                          std::move(main_slot))
            .match([](::fixy::Unit) noexcept {},
                   [](auto /*refusal*/) noexcept { ::fixy::fatal("the bench starts the threads of the row"); });
        std::move(seats).expect_empty("each seat of the row left the list");
        return ::fixy::Aligned<64 * kLines>{}(__builtin_addressof(barrier));
    });
}

// sample_form from a frame that is Line lines longer, so the barrier stands at a
// line of its own for each Line.
template <Form Kind, std::size_t Line>
[[nodiscard]] CRUCIBLE_NOINLINE bool sample_at_line(ThreadCount count, bench::Spread const& spread,
                                                    Samples& samples) noexcept {
    ::fixy::FixedArray<std::uint8_t, 64 * (Line + 1)> room{};
    bench::do_not_optimize(room);
    bool const is_at_first_line = sample_form<Kind>(count, spread, samples);
    bench::do_not_optimize(room);
    return is_at_first_line;
}

// The samples of one row at each line of the period (the line of a barrier).  One
// barrier of the walk stands at the first line, or the walk missed a line.
template <Form Kind, std::size_t... Lines>
[[nodiscard]] Samples run_form(ThreadCount count, bench::Spread const& spread,
                               std::index_sequence<Lines...> /*lines*/) noexcept {
    Samples samples{};
    std::uint32_t const at_first_line = (0U + ... + (sample_at_line<Kind, Lines>(count, spread, samples) ? 1U : 0U));
    if (at_first_line != 1) ::fixy::fatal("the walk put {} barriers at the first line of the period", at_first_line);
    return samples;
}

// Prints one row, and keeps its report for the JSON tail.
void keep_row(RowReports& reports, ThreadCount count, Form form, Samples const& samples) noexcept {
    ::fixy::HeapArray<double> times = ::fixy::mint_heap_array_with<double>(
        eff::testing::test().alloc, ::fixy::HeapCount<double>::constant<kSamples>(),
        [&samples](std::size_t index) noexcept {
            return static_cast<double>(*samples.view().get(index).expect("a row has kSamples samples"));
        });
    bench::Report report = bench::report_of_samples(
        bench::format_name("barrier {} threads {}", std::uint64_t{count.raw()},
                           form == Form::tree ? ::fixy::TextView{"tree"} : ::fixy::TextView{"central"}),
        ::fixy::ElementCount{1}, times);
    bench::print("{}  p50={} ns  p99={} ns  max={} ns  episodes={}\n", report.name.view(),
                 ::fixy::Fixed<0>{report.pct.p50}, ::fixy::Fixed<0>{report.pct.p99}, ::fixy::Fixed<0>{report.pct.max},
                 std::uint64_t{kSamples});
    bench::add_report(reports, std::move(report));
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
    RowReports reports{};
    for (ThreadCount const count : counts) {
        std::make_index_sequence<kLines> const lines{};
        keep_row(reports, count, Form::tree, run_form<Form::tree>(count, spread, lines));
        keep_row(reports, count, Form::central, run_form<Form::central>(count, spread, lines));
    }
    bench::emit_reports_json(reports.view(), bench::env_json());
    return 0;
}
