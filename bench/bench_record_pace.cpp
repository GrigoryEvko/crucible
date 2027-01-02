// What the record of an op costs a program that gives its ops at a pace.
//
// A program of PyTorch puts some microseconds of work between two ops.  The code of the record and
// the lines that it shares with the stages then leave the near caches, and a stage can read the
// ring at each moment.  So these times differ from the ones of a loop with no pause
// (bench_record_leaf), and they are what a program pays.
//
// The rows
//   The paces are 5 us, 1 us and 400 ns for an op, and the ops come at spread moments
//   (bench/recorded_program.h).  The program stands in the L3 group of the stages, as the recorder
//   places them, or in another one.  One more row has the pace of 5 us on a beat.
//
//   The last row has eight iterations of 100,000 ops at 400 ns.  There the program records on for
//   some ten milliseconds while the detect stage waits behind the build of the first region.  The
//   text of each row tells how many segments of the metadata log the program met with no pages.
//   Each one costs the program some page faults, and some of them in a run move the p99.9 to 3 us.
//
//   Each row holds the times of all ops.  A row `p99.9 of` beside it holds one number, the p99.9 of
//   the run.  The recorder has two or three slow ops in each segment of the metadata log of 1,024
//   ops, and only the p99.9 sees them.
//
//   The time of an op ends when its instructions are done, and its stores can still wait in the
//   store buffer (RecordEnd::executed).  The rows of bench_pipeline_load also hold that wait.
//
// The recorder loses no op here, because the program pauses at a full buffer.  At 400 ns it does so
// one time, while the stages build the first region, and that op is the longest one of its row.
//
// How far two runs can differ
//   The place of a program file in memory and the order of its sections move the p99.9 by 10 to
//   30 ns in each run of that file, and the p99 of some files is two times as large.  So one file of
//   each side cannot tell a slower code from an unlucky file.  A run beside main has nine files of
//   each side (utils/assay/loop/speed.py).  A compare by hand needs some copies of each program too.
//
// Run beside main
//   It is shorter and has no row on a beat (cmake/SpeedPrograms.cmake).  It gets six cores, so it
//   has the rows of one placement.  Six cores that no L3 group holds together put the stages into
//   two groups.  These rows have a name of their own, and both sides of the compare have them.

#include <crucible/Types.h>
#include <fixy/Aliases.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <foundation/effects/Effect.h>

#include "bench_harness.h"
#include "recorded_program.h"

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

using bench::recorded::Moments;
using bench::recorded::Outcome;
using bench::recorded::Outputs;
using bench::recorded::Program;

// 1 in a run beside main, which has less time.
#ifndef CRUCIBLE_PACE_BESIDE_MAIN
#define CRUCIBLE_PACE_BESIDE_MAIN 0
#endif
constexpr bool kIsBesideMain = CRUCIBLE_PACE_BESIDE_MAIN != 0;

// The cores that the pipeline gets: one for each stage and one for its own thread.
constexpr std::uint32_t kPipelineCores = 5;

struct Pace {
    ::fixy::TextView name;
    Program program;
};

constexpr std::uint32_t kLong = kIsBesideMain ? 2 : 4;
constexpr std::uint32_t kShort = kIsBesideMain ? 4 : 10;
[[nodiscard]] constexpr Program program_of(std::uint32_t iterations, std::uint32_t nanos_of_one_op,
                                           Moments moments) noexcept {
    return {.iterations = iterations,
            .nanos_of_one_op = nanos_of_one_op,
            .moments = moments,
            .end = bench::recorded::RecordEnd::executed};
}

constexpr Program kLongLoop{.iterations = 8,
                            .period = bench::recorded::kMostPeriod,
                            .nanos_of_one_op = 400,
                            .moments = Moments::spread,
                            .end = bench::recorded::RecordEnd::executed};

constexpr ::fixy::FixedArray<Pace, 5> kPaces{
    Pace{.name = ::fixy::TextView{"record at 5 us"}, .program = program_of(kLong, 5000, Moments::spread)},
    Pace{.name = ::fixy::TextView{"record at 1 us"}, .program = program_of(kShort, 1000, Moments::spread)},
    Pace{.name = ::fixy::TextView{"record at 400 ns"}, .program = program_of(kShort, 400, Moments::spread)},
    Pace{.name = ::fixy::TextView{"record at 5 us on a beat"}, .program = program_of(kLong, 5000, Moments::on_a_beat)},
    Pace{.name = ::fixy::TextView{"record at 400 ns, 8 iterations of 100,000 ops"}, .program = kLongLoop}};

struct Placement {
    ::fixy::TextView name;
    ::fixy::AffinityMask stages{};
};

// The first cores of the run apart from the one of the program that lie in its L3 group, or the
// first ones that lie outside of it.
[[nodiscard]] ::fixy::AffinityMask stages_of(bench::Cores const& cores, ::fixy::CpuIndex program, bool is_near) {
    ::fixy::AffinityMask const group = bench::read_l3_group(program);
    ::fixy::AffinityMask stages{};
    for (::fixy::CpuIndex const cpu : cores.slots()) {
        if (cpu == program || group.holds(cpu) != is_near || stages.popcount() == kPipelineCores) continue;
        stages = ::fixy::AffinityLattice::join(
            stages, ::foundation::algebra::lattices::mask_of_cpu(cpu).expect("a slot holds a CPU of a mask"));
    }
    return stages;
}

using Reports = ::fixy::FixedList<bench::Report, 20>;

void add_pace(Reports& reports, Placement const& placement, Outputs const& outputs, Pace const& pace) {
    Outcome outcome = bench::recorded::run_program(placement.stages, outputs, pace.program);
    ::fixy::FixedText<96> name{};
    bool const fits = name.append(pace.name).is_ok() && name.append(placement.name).is_ok();
    CRUCIBLE_BENCH_CHECK(fits && "the name of a row fits");
    bench::print("  {}: {} ns for an op of the program, {} segments with no pages\n", name.view(),
                 ::fixy::saturating_narrow<std::uint64_t>(outcome.program_nanos), outcome.late_segments);
    CRUCIBLE_BENCH_CHECK(!outcome.has_loss() && "a program that pauses lost an op");
    ::fixy::FixedText<96> tail_name{};
    bool const tail_fits =
        tail_name.append(::fixy::TextView{"p99.9 of "}).is_ok() && tail_name.append(name.view()).is_ok();
    CRUCIBLE_BENCH_CHECK(tail_fits && "the name of a row fits");
    bench::Report of_each_op =
        bench::report_of_samples(bench::name_of(name.view()), ::fixy::ElementCount{1}, outcome.record_nanos);
    ::fixy::HeapArray<double> tail = ::fixy::mint_heap_array(
        ::foundation::effects::testing::test().alloc, ::fixy::HeapCount<double>::constant<1>(), of_each_op.pct.p99_9);
    bench::add_report(reports, std::move(of_each_op));
    bench::add_report(reports,
                      bench::report_of_samples(bench::name_of(tail_name.view()), ::fixy::ElementCount{1}, tail));
}

}  // namespace

int main() {
    bench::print_system_info();
    bench::elevate_priority();
    bench::JsonTail const json = bench::env_json();
    bench::Cores const cores = bench::Cores::of_calling_thread();
    Outputs const outputs = bench::recorded::make_outputs();

    bench::print("=== record_pace ===\n");
    Reports reports{};
    // The places of the rows hold only on isolated cores, so a run with none has no row.
    for (::fixy::CpuIndex const program : cores.of_slot(bench::ThreadSlot{0})) {
        ::fixy::AffinityMask const near = stages_of(cores, program, true);
        ::fixy::AffinityMask const far = stages_of(cores, program, false);
        bool const has_group = near.popcount() == kPipelineCores || far.popcount() == kPipelineCores;
        ::fixy::AffinityMask const split =
            has_group ? ::fixy::AffinityMask{}
                      : cores.first_slots_apart(program,
                                                ::fixy::Quantity<::fixy::unit::Element, std::size_t>{kPipelineCores});
        ::fixy::FixedArray<Placement, 3> const placements{
            Placement{.name = ::fixy::TextView{", one L3 group"}, .stages = near},
            Placement{.name = ::fixy::TextView{", two L3 groups"}, .stages = far},
            Placement{.name = ::fixy::TextView{", stages in two L3 groups"}, .stages = split}};
        bench::run_on_core(::fixy::some(program), [&reports, &placements, &outputs] {
            for (Placement const& placement : placements.view()) {
                if (placement.stages.popcount() != kPipelineCores) continue;
                for (Pace const& pace : kPaces.view()) {
                    if (kIsBesideMain && pace.program.moments == Moments::on_a_beat) continue;
                    add_pace(reports, placement, outputs, pace);
                }
            }
        });
    }
    if (reports.size() == 0) bench::print("  no row: the run has fewer than {} isolated cores\n", kPipelineCores + 1);
    bench::emit_reports(reports.view(), json);
    return 0;
}
