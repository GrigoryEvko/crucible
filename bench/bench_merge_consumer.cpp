// The run of the merge consumer bench: it reads the arguments, measures the
// tiers of the cores, and runs the rows of each argument.  It also holds the
// rows of cost and the map (bench_merge_consumer_rows.h).

#include "bench_merge_consumer_rows.h"

namespace bench_merge {

namespace {

// ── The cost rows ──────────────────────────────────────────────────────

// The owner of the rings of the cost rows.  One thread runs each side, so it
// mints the proof of each side of each ring.
struct CostOwner final {
    using Spsc = ::fixy::concurrent::SpscRing<Item, kCostCells, CostOwner>;
    using Merge = ::fixy::concurrent::MergeRing<Item, ::fixy::concurrent::LaneCells{kCostCells},
                                                ::fixy::concurrent::LaneCount{1}, CostOwner>;

    [[nodiscard]] static constexpr auto spsc_producer() noexcept { return Spsc::producer_proof{}; }
    [[nodiscard]] static constexpr auto spsc_consumer() noexcept { return Spsc::consumer_proof{}; }
    [[nodiscard]] static Merge::ConsumerProof merge_consumer() noexcept { return Merge::ConsumerProof{}; }
};

// The state of the cost rows: the source of the copies and of the fills, and
// the two rings.
struct CostState {
    ::fixy::FixedArray<Item, kCostCells> source{};
    CostOwner::Spsc spsc{};
    CostOwner::Merge merge{};
};

// The report of a cost row: one sample for each kCostPops / 4 pops.  fill
// runs before the first pop and after each kCostPops pops, so one sample of
// four holds a fill, and the median holds none.
template <class Fill, class Pop>
[[nodiscard]] bench::Report measure_cost(::fixy::CpuIndex cpu, ::fixy::TextView part, Fill const& fill,
                                         Pop const& pop) {
    RowName name{};
    static_cast<void>(::fixy::format(name, "consumer cost [{} of {} items]", part, kPop)
                          .expect("the name of a latency report fits in 96 characters"));
    std::size_t left = 0;
    return bench::Run{name}
        .core(cpu)
        .batch(kCostPops / 4)
        .samples(kLatencySamples)
        .warmup(kLatencyWarmup)
        .max_wall_ms(kLatencyMs)
        .measure([&fill, &pop, &left] {
            if (left == 0) {
                fill();
                left = kCostPops;
            }
            pop();
            --left;
        });
}

// Runs the three cost rows on one state, and keeps their reports.  Each pop
// writes into the run of one keyed array, as the consumer of a batch does.
void run_cost_rows(::fixy::CpuIndex cpu, Reports& reports) {
    bench::print("\n=== cost: one core, a pop of {} items from {} cells ===\n", kPop, kCostCells);
    ::fixy::Box<CostState> boxed = ::fixy::mint_box<CostState>(eff::testing::test().alloc);
    boxed = ::fixy::with_mut(std::move(boxed), [cpu, &reports](CostState& state) noexcept {
        for (::fixy::Index<kCostCells> const index : state.source.indices())
            state.source.set(index, Item{index.raw() + 1});
        bench::CoreHold const hold{cpu};
        eff::cap::Nondet const nondet = eff::testing::test().nondet;
        auto out = ::fixy::mint_keyed(::fixy::fixed_array_owner<Item, kPop>);
        std::size_t offset = 0;
        ::fixy::FixedList<bench::Report, 3> rows{};
        // The lease borrows the ring, so it lives inside the frame of the run.
        out.with_mut([&state, &offset, &rows, cpu, nondet](auto run) noexcept {
            auto lease = state.merge.claim_lane(nondet).expect("a merge ring of one lane has a free lane");
            CostOwner::Spsc::ProducerPosition producer = state.spsc.open_producer(CostOwner::spsc_producer());
            CostOwner::Spsc::ConsumerPosition consumer = state.spsc.open_consumer(CostOwner::spsc_consumer());
            auto const keep = [&rows](bench::Report&& report) noexcept {
                static_cast<void>(rows.append(std::move(report)).expect("the cost rows are three"));
            };
            keep(measure_cost(
                cpu, "copy", [] {},
                [&state, &offset, &run] {
                    run = ::fixy::reborrow(std::move(run), [&state, &offset](auto lent) noexcept {
                        static_cast<void>(
                            ::fixy::copy(::fixy::take_prefix_up_to(std::move(lent), kPop),
                                         state.source.view().window(offset, kPop).expect("the source has a batch"))
                                .expect("the run and the window hold one batch each"));
                    });
                    offset = offset + kPop == kCostCells ? 0 : offset + kPop;
                }));
            keep(measure_cost(
                cpu, "spsc pop",
                [&state, &producer] {
                    std::size_t const pushed =
                        state.spsc.try_push_batch_proven(CostOwner::spsc_producer(), producer, state.source.view());
                    bench::do_not_optimize(pushed);
                },
                [&state, &run, &consumer] {
                    auto [count, back] = ::fixy::reborrow(std::move(run), [&state, &consumer](auto lent) noexcept {
                        return state.spsc.try_pop_batch_proven(CostOwner::spsc_consumer(), consumer, std::move(lent));
                    });
                    run = std::move(back);
                    bench::do_not_optimize(count);
                }));
            keep(measure_cost(
                cpu, "merge pop",
                [&state, &lease] {
                    ::fixy::View<Item const> rest = state.source.view();
                    std::size_t const pushed = lease.try_push_batch(rest);
                    bench::do_not_optimize(pushed);
                },
                [&state, &run, nondet] {
                    auto [count, back] = ::fixy::reborrow(std::move(run), [&state, nondet](auto lent) noexcept {
                        return state.merge.try_pop_batch(CostOwner::merge_consumer(), nondet, std::move(lent));
                    });
                    run = std::move(back);
                    bench::do_not_optimize(count);
                }));
            std::move(lease).release();
        });
        std::move(rows).drain([&reports](bench::Report&& report) noexcept {
            report.print_text();
            bench::add_report(reports, std::move(report));
        });
    });
}

// ── The arguments ──────────────────────────────────────────────────────

// Prints the median round trip of one line between each pair of the cores of
// the run, one line for each core.  Complexity: quadratic in the cores.
void print_round_trip_map(bench::Spread const& spread) {
    CpuList cpus{};
    for (std::uint32_t slot = 0; slot < spread.count() && cpus.size() < kMaxWriters; ++slot) {
        for (::fixy::CpuIndex const cpu : spread.of_slot(bench::ThreadSlot{slot}))
            static_cast<void>(cpus.append(cpu).expect("a map holds at most kMaxWriters cores"));
    }
    bench::print("\n=== map: the round trip of one line between {} cores in ns ===\n", cpus.size());
    for (::fixy::CpuIndex const row : cpus) {
        bench::print("  cpu{}:", bench::printed_cpu(::fixy::some(row)));
        for (::fixy::CpuIndex const column : cpus)
            bench::print(" {}", column == row ? std::uint64_t{0} : measure_round_trip(row, column));
        bench::print("\n");
    }
}

// The rows that the arguments name, or the rows of floor and of cost when no
// argument names one.
enum class Rows : std::uint8_t {
    floor_and_cost,
    floor,
    scale,
    lines,
    tails,
    push,
    groups,
    cost,
    map,
    hold_line,
    hold_ring,
    hold_lane,
    hold_kept,
    hold_merge,
    hold_visit,
};

// The names of the arguments of the rows.
struct RowsName {
    ::fixy::TextView name{};
    Rows rows = Rows::floor_and_cost;
};

[[nodiscard]] Rows rows_of(::fixy::os::Args const& arguments) noexcept {
    ::fixy::FixedArray<RowsName, 14> const names{
        RowsName{"floor", Rows::floor},
        RowsName{"scale", Rows::scale},
        RowsName{"lines", Rows::lines},
        RowsName{"tails", Rows::tails},
        RowsName{"push", Rows::push},
        RowsName{"groups", Rows::groups},
        RowsName{"cost", Rows::cost},
        RowsName{"map", Rows::map},
        RowsName{"hold-line", Rows::hold_line},
        RowsName{"hold-ring", Rows::hold_ring},
        RowsName{"hold-lane", Rows::hold_lane},
        RowsName{"hold-kept", Rows::hold_kept},
        RowsName{"hold-merge", Rows::hold_merge},
        RowsName{"hold-visit", Rows::hold_visit},
    };
    Rows rows = Rows::floor_and_cost;
    for (::fixy::CText const argument : arguments) {
        for (RowsName const& each : names) {
            if (argument.view() == each.name) rows = each.rows;
        }
    }
    return rows;
}

// The CPU of the reader: the CPU that an argument names, which must be a slot
// of the run, or the CPU of slot 0 when no argument names one.  Complexity:
// linear in the slots.
[[nodiscard]] ::fixy::CpuIndex reader_of(::fixy::os::Args const& arguments, bench::Spread const& spread) noexcept {
    ::fixy::CpuIndex reader = spread.of_slot(bench::kMeasuringSlot).expect("a run has the slot of the main thread");
    for (::fixy::CText const argument : arguments) {
        std::uint32_t const number = ::fixy::parse<std::uint32_t>(argument.view()).value_or(0xFFFFFFFF);
        for (std::uint32_t slot = 0; slot < spread.count(); ++slot) {
            for (::fixy::CpuIndex const cpu : spread.of_slot(bench::ThreadSlot{slot})) {
                if (cpu.raw() == number) reader = cpu;
            }
        }
    }
    return reader;
}

// Runs the rows that take writers, after the measure of the tiers.
void run_writer_rows(Rows rows, bench::Spread const& spread, ::fixy::CpuIndex reader_cpu, Reports& reports) {
    bool const is_claim = spread.source() == bench::SpreadSource::Claim;
    RowPlace place{.prefix = is_claim ? ::fixy::TextView{} : ::fixy::TextView{"advisory "},
                   .reader = reader_cpu,
                   .cores = measure_cores(spread, reader_cpu)};
    place.tiers = assign_tiers(place.cores);
    print_tiers(place.cores, place.tiers, reader_cpu, place.prefix);
    switch (rows) {
        case Rows::floor_and_cost:
        case Rows::floor:
            run_floor_rows(place, reports);
            break;
        case Rows::scale:
            run_scale_rows(place, reports);
            break;
        case Rows::lines:
            run_line_rows(place, reports);
            break;
        case Rows::tails:
            run_tail_rows(place, reports);
            break;
        case Rows::push:
            run_push_rows(place, reports);
            break;
        case Rows::groups:
            run_group_rows(place, reports);
            break;
        case Rows::hold_line:
            hold_reader(HeldKind::line, place);
            break;
        case Rows::hold_ring:
            hold_reader(HeldKind::ring, place);
            break;
        case Rows::hold_lane:
            hold_reader(HeldKind::lane, place);
            break;
        case Rows::hold_kept:
            hold_reader(HeldKind::kept, place);
            break;
        case Rows::hold_merge:
            hold_reader(HeldKind::merge, place);
            break;
        case Rows::hold_visit:
            hold_reader(HeldKind::visit, place);
            break;
        case Rows::cost:
        case Rows::map:
        default:
            break;
    }
}

// The bench with the arguments of main (the rows of each argument).
int run_bench(::fixy::os::Args const& arguments) {
    bench::print_system_info();
    bench::elevate_priority();
    bench::Spread const spread = bench::Spread::of_calling_thread();
    ::fixy::CpuIndex const reader_cpu = reader_of(arguments, spread);
    Rows const rows = rows_of(arguments);
    if (rows == Rows::map) {
        print_round_trip_map(spread);
        return 0;
    }
    Reports reports{};
    if (rows != Rows::cost) run_writer_rows(rows, spread, reader_cpu, reports);
    if (rows == Rows::cost || rows == Rows::floor_and_cost) run_cost_rows(reader_cpu, reports);
    bench::emit_reports_json(reports.view(), bench::env_json());
    return 0;
}

}  // namespace

}  // namespace bench_merge

int main() { return bench_merge::run_bench(::fixy::os::args()); }
