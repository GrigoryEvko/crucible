// The run of the allocation scaling bench: it reads the arguments, runs the
// rows of each allocator of the build, and prints the time ratios.
// bench_alloc_scaling_rows.h holds the rows and the arguments.

#include <fixy/os/Args.h>

#include "bench_alloc_scaling_rows.h"

namespace bench_alloc {

// The layout of the Tally of bench_alloc_scaling_rows.h.  A gap word lies
// between two counters, and each Tally holds its own cache line.  With
// adjacent counters GCC joins the updates of two counters into one 16-byte
// load and one 16-byte store.  The 8-byte store of the live bytes of a take
// then cannot forward to the 16-byte load of the next give, and each op of
// each allocator waits for the store to reach the cache.
static_assert(alignof(Tally) == 64 && sizeof(Tally) == 64, "each Tally holds one cache line of its own");
static_assert(std::meta::offset_of(^^Tally::allocations).bytes == 0
                  && std::meta::offset_of(^^Tally::gap_after_allocations).bytes == 8
                  && std::meta::offset_of(^^Tally::releases).bytes == 16
                  && std::meta::offset_of(^^Tally::gap_after_releases).bytes == 24
                  && std::meta::offset_of(^^Tally::live_bytes).bytes == 32,
              "a gap word lies between two counters of a Tally, so GCC joins no two updates");

namespace {

// The allocator or the row that an argument names, or none.
[[nodiscard]] ::fixy::Option<AllocatorKind> allocator_of(::fixy::TextView argument) noexcept {
    ::fixy::FixedArray<AllocatorKind, kAllocatorKinds> const kinds{
        AllocatorKind::base,  AllocatorKind::jemalloc, AllocatorKind::mimalloc, AllocatorKind::snmalloc,
        AllocatorKind::glibc, AllocatorKind::floor,    AllocatorKind::own};
    for (AllocatorKind const kind : kinds) {
        if (argument == name_of(kind)) return ::fixy::some(kind);
    }
    return ::fixy::none;
}

[[nodiscard]] ::fixy::Option<RowKind> row_of(::fixy::TextView argument) noexcept {
    for (std::size_t raw = 0; raw < kRowKinds; ++raw) {
        RowKind const kind =
            ::fixy::enum_from<RowKind>(static_cast<std::uint8_t>(raw)).expect("each index below kRowKinds names a row");
        if (argument == name_of(kind)) return ::fixy::some(kind);
    }
    return ::fixy::none;
}

// The selection of the arguments, and each count of threads (the arguments).
// Complexity: linear in the arguments.
[[nodiscard]] Arguments arguments_of(::fixy::os::Args const& arguments, bench::Spread const& spread) noexcept {
    Arguments result{};
    bool has_allocator = false;
    bool has_row = false;
    bool has_count = false;
    auto const add = [&result, &spread](ThreadCount threads) noexcept {
        if (threads.raw() > spread.count() || threads.raw() > kMaxThreads) {
            ::fixy::fatal("a row of {} threads is larger than the {} slots of the run, or than {}", threads.raw(),
                          spread.count(), kMaxThreads);
        }
        static_cast<void>(result.counts.append(threads).expect("a run has at most kMaxRows counts"));
    };
    add(ThreadCount{1});
    if (spread.count() >= 2) add(ThreadCount{2});
    bool is_program = true;
    for (::fixy::CText const argument : arguments) {
        if (is_program) {
            is_program = false;
            continue;
        }
        ::fixy::Option<AllocatorKind> const allocator = allocator_of(argument.view());
        if (allocator.is_some()) {
            result.selection.allocators.set(
                ::fixy::Index<kAllocatorKinds>::check(
                    static_cast<std::size_t>(::fixy::Option<AllocatorKind>{allocator}.value_or(AllocatorKind::base)))
                    .expect("an allocator kind is below kAllocatorKinds"),
                true);
            has_allocator = true;
            continue;
        }
        ::fixy::Option<RowKind> const row = row_of(argument.view());
        if (row.is_some()) {
            result.selection.rows.set(
                ::fixy::Index<kRowKinds>::check(
                    static_cast<std::size_t>(::fixy::Option<RowKind>{row}.value_or(RowKind::larson)))
                    .expect("a row kind is below kRowKinds"),
                true);
            has_row = true;
            continue;
        }
        std::uint32_t const threads =
            ::fixy::parse<std::uint32_t>(argument.view())
                .match([](std::uint32_t parsed) noexcept { return parsed; },
                       [&argument](::fixy::ParseError) noexcept -> std::uint32_t {
                           ::fixy::fatal("the argument '{}' names no allocator, no row and no count of threads",
                                         argument.view());
                       });
        has_count = true;
        if (threads > 2) add(ThreadCount{threads});
    }
    if (!has_count) {
        for (std::uint32_t threads = 4; threads <= 16 && threads <= spread.count(); threads *= 2)
            add(ThreadCount{threads});
    }
    if (!has_allocator) result.selection.allocators.fill(true);
    if (!has_row) result.selection.rows.fill(true);
    return result;
}

// The summary of an allocator with the key of a summary of another one, or
// none.  Complexity: linear in the rows.
[[nodiscard]] ::fixy::Option<Summary> summary_of(RunRecord const& record, AllocatorKind kind,
                                                 Summary const& other) noexcept {
    for (Summary const& summary : record.summaries) {
        bool const is_same_row = summary.row == other.row && summary.threads == other.threads
                              && summary.placement == other.placement && summary.size == other.size;
        if (summary.allocator == kind && is_same_row) return ::fixy::some(summary);
    }
    return ::fixy::none;
}

// The threads of a row whose ops the items count: one of each pair of
// xmalloc, and each thread of another row.
[[nodiscard]] std::uint32_t item_threads_of(Summary const& summary) noexcept {
    return summary.row == RowKind::xmalloc ? summary.threads.raw() / 2 : summary.threads.raw();
}

// A time or a ratio in hundredths, for the text of a row.  The hundredths of a
// part of one are its percent.
[[nodiscard]] std::uint64_t centi_of(double value) noexcept { return static_cast<std::uint64_t>(value * 100.0 + 0.5); }

// Prints, for each row that the floor ran too, the time of one thread for one
// item, the time of the floor, and the rest, which is the part of the
// allocator (the floors of a row).  A row below its floor has no part of the
// allocator, and the text says so.  Complexity: quadratic in the rows.
void print_allocator_parts(RunRecord const& record) noexcept {
    bool has_floor = false;
    for (Summary const& summary : record.summaries)
        has_floor = has_floor || summary.allocator == AllocatorKind::floor;
    if (!has_floor) return;
    ::fixy::report(
        ::fixy::Sink::Out,
        "\n=== the time of one thread for one item: the row, its floor, and the part of the allocator ===\n");
    for (Summary const& summary : record.summaries) {
        if (summary.allocator == AllocatorKind::floor) continue;
        ::fixy::Option<Summary> const floor = summary_of(record, AllocatorKind::floor, summary);
        if (floor.is_none()) continue;
        double const threads = static_cast<double>(item_threads_of(summary));
        double const row_ns = summary.item_ns * threads;
        double const floor_ns = ::fixy::Option<Summary>{floor}.value_or(Summary{}).item_ns * threads;
        std::uint64_t const row = centi_of(row_ns);
        std::uint64_t const bound = centi_of(floor_ns);
        ::fixy::report(::fixy::Sink::Out, "  {} {}, {} threads: {}.{}{} ns, floor {}.{}{} ns, ",
                       name_of(summary.allocator), name_of(summary.row), summary.threads.raw(), row / 100,
                       row % 100 / 10, row % 10, bound / 100, bound % 100 / 10, bound % 10);
        if (row_ns <= floor_ns) {
            ::fixy::report(::fixy::Sink::Out, "the row is not above its floor\n");
            continue;
        }
        std::uint64_t const part = centi_of(row_ns - floor_ns);
        ::fixy::report(::fixy::Sink::Out, "allocator {}.{}{} ns, {}% of the row\n", part / 100, part % 100 / 10,
                       part % 10, centi_of((row_ns - floor_ns) / row_ns));
    }
}

// Prints the time of the base over the time of each reference for each row
// that the two ran (the time ratios).  Complexity: quadratic in the rows.
void print_time_ratios(RunRecord const& record) noexcept {
    auto const is_reference = [](Summary const& summary) noexcept {
        return summary.allocator != AllocatorKind::base && !is_floor(summary.allocator);
    };
    bool has_reference = false;
    for (Summary const& summary : record.summaries)
        has_reference = has_reference || is_reference(summary);
    if (!has_reference) return;
    ::fixy::report(::fixy::Sink::Out,
                   "\n=== the time of the base over the time of each reference: above 1.00 the base is slower ===\n");
    for (Summary const& summary : record.summaries) {
        if (!is_reference(summary)) continue;
        ::fixy::Option<Summary> const base = summary_of(record, AllocatorKind::base, summary);
        if (base.is_none() || summary.item_ns <= 0.0) continue;
        double const base_ns = ::fixy::Option<Summary>{base}.value_or(Summary{}).item_ns;
        std::uint64_t const centi_ratio = centi_of(base_ns / summary.item_ns);
        ::fixy::report(::fixy::Sink::Out, "  {} {}, {} threads, {} bytes{}{}: {}.{}{}\n", name_of(summary.allocator),
                       name_of(summary.row), summary.threads.raw(), summary.size,
                       summary.row == RowKind::pair ? ::fixy::TextView{", "} : ::fixy::TextView{},
                       summary.row == RowKind::pair ? name_of(summary.placement) : ::fixy::TextView{},
                       centi_ratio / 100, centi_ratio % 100 / 10, centi_ratio % 10);
    }
}

int run_bench(::fixy::os::Args const& arguments) {
    bench::print_system_info();
    bench::elevate_priority();
    bench::Spread const spread = bench::Spread::of_calling_thread();
    Arguments const selected = arguments_of(arguments, spread);
    if (spread.source() == bench::SpreadSource::Claim) {
        ::fixy::report(::fixy::Sink::Out, "  slots: the {} claimed cores, slot k on core k, from cpu{}\n",
                       spread.count(), bench::printed_cpu(spread.of_slot(bench::kMeasuringSlot)));
    } else {
        ::fixy::report(::fixy::Sink::Out,
                       "  NOTE: no claimed core.  The {} slots take one CPU of each core of the affinity, then the "
                       "SMT siblings, and other work can use them, so each row is noisy\n",
                       spread.count());
    }
    ::fixy::report(::fixy::Sink::Out, "  the references of this build:{}{}{} glibc of the host\n",
#if defined(CRUCIBLE_BENCH_JEMALLOC)
                   ::fixy::TextView{" jemalloc 5.4.0"},
#else
                   ::fixy::TextView{" (no jemalloc)"},
#endif
#if defined(CRUCIBLE_BENCH_MIMALLOC)
                   ::fixy::TextView{" mimalloc 3.7.0"},
#else
                   ::fixy::TextView{" (no mimalloc)"},
#endif
#if defined(CRUCIBLE_BENCH_SNMALLOC)
                   ::fixy::TextView{" snmalloc 0.7.6"}
#else
                   ::fixy::TextView{" (no snmalloc)"}
#endif
    );
    for (ThreadCount const threads : selected.counts) {
        if (threads.raw() > bench::kPauseThreads) {
            ::fixy::report(::fixy::Sink::Out,
                           "  NOTE: a row of {} threads has more threads than the {} that the pause check reads\n",
                           threads.raw(), bench::kPauseThreads);
        }
    }
    // The record of the run lives on the heap, and the rows run in the frame
    // of its Box.
    ::fixy::Box<RunRecord> record = ::fixy::mint_box<RunRecord>(bench_alloc());
    record = ::fixy::with_mut(std::move(record), [&spread, &selected](RunRecord& held) noexcept {
        run_base_rows(spread, selected, held);
#if defined(CRUCIBLE_BENCH_JEMALLOC)
        run_jemalloc_rows(spread, selected, held);
#endif
#if defined(CRUCIBLE_BENCH_MIMALLOC)
        run_mimalloc_rows(spread, selected, held);
#endif
#if defined(CRUCIBLE_BENCH_SNMALLOC)
        run_snmalloc_rows(spread, selected, held);
#endif
        run_glibc_rows(spread, selected, held);
        run_floor_rows(spread, selected, held);
        print_allocator_parts(held);
        print_time_ratios(held);
        bench::emit_reports_json(held.reports.view(), bench::env_json());
    });
    return 0;
}

}  // namespace

}  // namespace bench_alloc

int main() { return bench_alloc::run_bench(::fixy::os::args()); }
