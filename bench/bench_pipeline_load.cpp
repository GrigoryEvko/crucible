// A program that gives its ops to the background pipeline at a fixed pace, and what it loses.
//
// The program is the one of bench/recorded_program.h: a loop of 60,000 ops with four records each.
// When a stage is slower than the program, its queues fill, and at last the trace ring or the
// metadata log refuses an op.  The region of that iteration then never comes.
//
// The first rows hold a bound: the bench fails when the pipeline loses one op of forty iterations
// at one microsecond.  Two programs run:
//   equal   each iteration is equal to the one before, but its storages have new addresses.  The
//           build stage compares it and builds no region (crucible/RegionBase.h)
//   marks   the same, and the program marks the start of each iteration, as the step of an
//           optimizer does
// The time of a row is the time of one record for the program, while the pipeline works beside it.
//
// The last row is the fastest pace at which the first program loses nothing, from a ladder of
// paces.  A smaller value is better.  The program itself needs some hundred nanoseconds for one
// op, so the ladder ends at the first pace that the program does not reach.  All runs share one
// process, so a build of the ladder finds a heap with warm pages.  In a fresh process, each build
// takes longer.  A run beside main leaves the ladder out, because it takes some seconds.

#include <crucible/RecordPauses.h>
#include <fixy/Aliases.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <foundation/effects/Effect.h>

#include "bench_harness.h"
#include "recorded_program.h"

#include <cstdint>

namespace {

using bench::recorded::Marks;
using bench::recorded::Outcome;
using bench::recorded::Outputs;

constexpr std::uint32_t kIterations = 40;
constexpr std::uint32_t kBoundNanos = 1000;

// One kept time for so many ops, so that a run keeps a small list.  A segment of the metadata log
// holds a power of two of these ops, and some of them cost more: the ones that prepare the next
// segment and the first one in it.  A step of a power of two would keep these alone of each
// segment and too few of the others.  With a prime step, each place of a segment counts alike.
constexpr std::uint32_t kOpsOfOneSample = 17;

// The program never pauses, so a pipeline that is too slow loses ops, and the bench sees it.
[[nodiscard]] Outcome run_program(::fixy::AffinityMask const& pipeline_cores, Outputs const& outputs,
                                  std::uint32_t nanos_of_one_op, Marks marks) {
    return bench::recorded::run_program(pipeline_cores, outputs,
                                        {.iterations = kIterations,
                                         .nanos_of_one_op = nanos_of_one_op,
                                         .marks = marks,
                                         .ops_of_one_sample = kOpsOfOneSample,
                                         .longest_pause = crucible::RecordPauses::Time{0}});
}

// A row with the bound of zero lost ops.
[[nodiscard]] bench::Report report_with_no_loss(::fixy::AffinityMask const& pipeline_cores, Outputs const& outputs,
                                                ::fixy::TextView name, Marks marks) {
    Outcome outcome = run_program(pipeline_cores, outputs, kBoundNanos, marks);
    bench::print("  {}: {} ops refused by the ring, {} ops with no room in the log\n", name,
                 outcome.refused_by_the_ring, outcome.refused_by_the_log);
    CRUCIBLE_BENCH_CHECK(!outcome.has_loss() && "the pipeline lost an op of the program");
    return bench::report_of_samples(bench::name_of(name), ::fixy::ElementCount{1}, outcome.record_nanos);
}

// The paces of the ladder in ns, from the slowest one.
constexpr ::fixy::FixedArray<std::uint32_t, 10> kPaces{1000, 800, 600, 500, 450, 400, 350, 300, 250, 200};

// The fastest pace of the ladder before the first one that loses an op or that the program does
// not reach.
[[nodiscard]] bench::Report report_fastest_pace(::fixy::AffinityMask const& pipeline_cores, Outputs const& outputs) {
    std::uint32_t fastest = 0;
    for (std::uint32_t const pace : kPaces) {
        Outcome const outcome = run_program(pipeline_cores, outputs, pace, Marks::none);
        bench::print("  {} ns for an op: {} ops refused by the ring, {} ops with no room in the log\n", pace,
                     outcome.refused_by_the_ring, outcome.refused_by_the_log);
        if (!outcome.has_reached(pace)) {
            bench::print("  the program itself takes {} ns for an op, so the ladder ends\n",
                         ::fixy::saturating_narrow<std::uint64_t>(outcome.program_nanos));
            break;
        }
        if (outcome.has_loss()) break;
        fastest = pace;
    }
    CRUCIBLE_BENCH_CHECK(fastest != 0 && "the pipeline lost an op, or the program was late, at the slowest pace");
    ::fixy::HeapArray<double> sample =
        ::fixy::mint_heap_array(::foundation::effects::testing::test().alloc, ::fixy::HeapCount<double>::constant<1>(),
                                static_cast<double>(fastest));
    return bench::report_of_samples(bench::name_of(::fixy::TextView{"fastest pace with no lost op"}),
                                    ::fixy::ElementCount{1}, sample);
}

// False in a run beside main (cmake/SpeedPrograms.cmake), which gives the definition 0.
#ifndef CRUCIBLE_LOAD_LADDER
#define CRUCIBLE_LOAD_LADDER 1
#endif
constexpr bool kHasLadder = CRUCIBLE_LOAD_LADDER != 0;

}  // namespace

int main() {
    bench::print_system_info();
    bench::elevate_priority();
    bench::JsonTail const json = bench::env_json();
    ::fixy::AffinityMask const pipeline_cores = bench::Cores::of_calling_thread().from_slot(bench::ThreadSlot{1});
    Outputs const outputs = bench::recorded::make_outputs();

    bench::print("=== pipeline_load ===\n");
    ::fixy::FixedList<bench::Report, 3> reports{};
    bench::add_report(reports,
                      report_with_no_loss(pipeline_cores, outputs,
                                          ::fixy::TextView{"record at 1 us, 40 equal iterations"}, Marks::none));
    bench::add_report(reports, report_with_no_loss(pipeline_cores, outputs,
                                                   ::fixy::TextView{"record at 1 us, 40 marked iterations"},
                                                   Marks::each_iteration));
    if constexpr (kHasLadder) bench::add_report(reports, report_fastest_pace(pipeline_cores, outputs));
    bench::emit_reports(reports.view(), json);
    return 0;
}
