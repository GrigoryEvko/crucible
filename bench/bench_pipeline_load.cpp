// A program that gives its ops to the background pipeline at a fixed pace, and what it loses.
//
// The program runs a loop of 60,000 ops with four records each, as an iteration of a large model
// does, and it records one op at each step of a clock.  The pipeline drains, detects, builds and
// publishes beside it, each stage on a core of its own.  When a stage is slower than the program,
// its queues fill, and at last the trace ring or the metadata log refuses an op.  The region of
// that iteration then never comes.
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

#include <crucible/IterationDetector.h>
#include <crucible/TensorMeta.h>
#include <crucible/TraceRing.h>
#include <crucible/Types.h>
#include <crucible/Vigil.h>
#include <fixy/Aliases.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <foundation/effects/Effect.h>

#include "bench_harness.h"
#include "../test/test_harness.h"

#include <cstddef>
#include <cstdint>
#include <utility>

namespace {

using crucible::TensorMeta;
using crucible::TraceRing;
using crucible::Vigil;

constexpr std::uint32_t kPeriod = 60000;
constexpr std::uint32_t kIterations = 40;
constexpr std::uint32_t kRecords = 4;
constexpr std::uint32_t kBoundNanos = 1000;

// One kept time for so many ops, so that a run keeps a small list.  A segment of the metadata log
// holds a power of two of these ops, and two of them cost more: the one that prepares the next
// segment and the first one in it.  A step of a power of two would keep these two alone of each
// segment and too few of the others.  With a prime step, each place of a segment counts alike.
constexpr std::uint32_t kOpsOfOneSample = 17;

enum class Marks : std::uint8_t {
    none,
    each_iteration,
};

// The steps of a loop: a new storage for each op, read by three of the next fifty.
[[nodiscard]] std::uint64_t mix(std::uint64_t word) noexcept {
    word = (word ^ (word >> 30)) * 0xBF58476D1CE4E5B9ULL;
    word = (word ^ (word >> 27)) * 0x94D049BB133111EBULL;
    return word ^ (word >> 31);
}

[[nodiscard]] TensorMeta output_of(std::uint64_t place) noexcept {
    TensorMeta meta{};
    ::fixy::FixedArray<crucible::TensorDim, 2> const dims{
        crucible::tensor_dim(::fixy::wrapping_narrow<std::int64_t>(1 + mix(place) % 500)),
        crucible::tensor_dim(::fixy::wrapping_narrow<std::int64_t>(1 + mix(place * 7 + 3) % 500))};
    meta.set_shape(crucible::contiguous_tensor_shape(crucible::TensorSizes{dims.view()}).expect("a shape of rank 2"));
    meta.dtype = crucible::ScalarType::Float;
    meta.device_type = crucible::DeviceType::CUDA;
    meta.device_idx = 0;
    return meta;
}

// The output of each op of the loop, with no address.
using Outputs = ::fixy::HeapArray<TensorMeta>;

[[nodiscard]] Outputs make_outputs() noexcept {
    return ::fixy::mint_heap_array_with<TensorMeta>(::foundation::effects::testing::test().alloc,
                                                    ::fixy::HeapCount<TensorMeta>::constant<kPeriod>(),
                                                    [](std::size_t place) noexcept { return output_of(place); });
}

// The record of the storage that the op at place makes in an iteration.  Each iteration has new
// addresses and new generations.
[[nodiscard]] TensorMeta record_of(Outputs const& outputs, std::uint32_t iteration, std::uint32_t place) noexcept {
    TensorMeta meta = *outputs.get(place).expect("a place of the loop");
    std::uint64_t const number = std::uint64_t{iteration} * kPeriod + place + 1;
    meta.data_ptr = crucible::mint_synthetic_data_ptr(crucible::SyntheticAddress{number << 20});
    meta.storage_generation = crucible::StorageGeneration::known(
        crucible::AllocationCount{::fixy::narrow<std::uint32_t>(number).expect("a run has fewer storages")});
    return meta;
}

// What a run lost, the time of its records, and the time that the program took for one op.
struct Outcome {
    std::uint64_t refused_by_the_ring = 0;
    std::uint64_t refused_by_the_log = 0;
    double program_nanos = 0.0;
    ::fixy::HeapArray<double> record_nanos{};

    [[nodiscard]] bool has_loss() const noexcept { return refused_by_the_ring + refused_by_the_log != 0; }
    // True when the program recorded its ops at the pace, within one hundredth.
    [[nodiscard]] bool has_reached(std::uint32_t pace) const noexcept {
        return program_nanos <= static_cast<double>(pace) * 1.01;
    }
};

[[nodiscard]] Outcome run_program(::fixy::AffinityMask const& pipeline_cores, Outputs const& outputs,
                                  std::uint32_t nanos_of_one_op, Marks marks) {
    // The program never pauses, so a pipeline that is too slow loses ops, and the bench sees it.
    Vigil vigil = bench::run_on_cores(pipeline_cores, [] {
        Vigil::Config config{};
        config.longest_pause = crucible::RecordPauses::Time{0};
        return crucible::mint_vigil(::fixy::InitLoadCtx{::foundation::effects::testing::init()}, std::move(config));
    });
    ::fixy::TestRunnerCtx const waiter{::foundation::effects::testing::test()};
    vigil.flush(waiter).expect("the pipeline of the bench runs");
    constexpr std::uint32_t kOps = kPeriod * kIterations;
    Outcome outcome{};
    constexpr std::uint32_t kSamples = (kOps + kOpsOfOneSample - 1) / kOpsOfOneSample;
    outcome.record_nanos = ::fixy::mint_heap_array(::foundation::effects::testing::test().alloc,
                                                   ::fixy::HeapCount<double>::constant<kSamples>(), 0.0);
    double const cycles_of_one_op = static_cast<double>(nanos_of_one_op) / bench::Timer::ns_per_cycle();
    std::uint64_t const start = bench::rdtsc_start();
    std::uint32_t op = 0;
    for (std::uint32_t iteration = 0; iteration < kIterations; ++iteration) {
        if (marks == Marks::each_iteration) {
            crucible::VigilFgCtx const fg = vigil.mint_producer_context();
            vigil.mark_iteration_entry(fg);
            static_cast<void>(vigil.take_entry_marks(fg));
        }
        for (std::uint32_t place = 0; place < kPeriod; ++place) {
            ::fixy::FixedArray<TensorMeta, kRecords> records{};
            for (auto const index : records.indices()) {
                std::uint32_t const back =
                    index.raw() + 1 == kRecords
                        ? 0U
                        : ::fixy::wrapping_narrow<std::uint32_t>(1 + mix(place * 31ULL + index.raw()) % 50);
                records.set(index, record_of(outputs, iteration, place < back ? place : place - back));
            }
            TraceRing::Entry entry{};
            entry.schema_hash = crucible::SchemaHash{0x1000ULL + place};
            entry.shape_hash = crucible::ShapeHash{0x90000ULL + place};
            entry.num_inputs = kRecords - 1;
            entry.num_outputs = 1;
            std::uint64_t taken = 0;
            static_cast<void>(crucible::test::with_synthetic_op(
                entry, records, kRecords, [&vigil, &taken](crucible::ValidatedOp const& valid) noexcept {
                    std::uint64_t const from = bench::rdtsc_start();
                    bool const is_taken = vigil.record_op(valid);
                    taken = bench::rdtsc_end() - from;
                    return is_taken;
                }));
            if (op % kOpsOfOneSample == 0)
                outcome.record_nanos.set(op / kOpsOfOneSample,
                                         static_cast<double>(taken) * bench::Timer::ns_per_cycle());
            ++op;
            std::uint64_t const next =
                start + ::fixy::saturating_narrow<std::uint64_t>(static_cast<double>(op) * cycles_of_one_op);
            while (bench::rdtsc_start() < next)
                CRUCIBLE_SPIN_PAUSE;
        }
    }
    outcome.program_nanos =
        static_cast<double>(bench::rdtsc_start() - start) * bench::Timer::ns_per_cycle() / static_cast<double>(kOps);
    vigil.flush(waiter).expect("the pipeline of the bench runs");
    outcome.refused_by_the_ring = vigil.ring_drops();
    outcome.refused_by_the_log = vigil.meta_log_figures().refused_ops;
    return outcome;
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
    Outputs const outputs = make_outputs();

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
