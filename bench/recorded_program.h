#pragma once

// A program that gives its ops to the background pipeline at a pace, for the benches of the recorder.
//
// The program runs a loop of 60,000 ops or more with four records each, as an iteration of a large
// model does, and it records one op at each step of a clock.  The pipeline drains, detects, builds and
// publishes beside it, each stage on a core of its own.  Each iteration is equal to the one before,
// but its storages have new addresses, so the build stage builds one region and compares the others
// (crucible/RegionBase.h).
//
// The program makes the entry and the records of an op on its stack just before the clock starts,
// because a dispatch makes them there.  An op out of a list in memory would charge the record with
// the reads of that list, which miss the caches at a slow pace.

#include <crucible/IterationDetector.h>
#include <crucible/RecordPauses.h>
#include <crucible/TensorMeta.h>
#include <crucible/TraceRing.h>
#include <crucible/Types.h>
#include <crucible/Vigil.h>
#include <fixy/Aliases.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <foundation/effects/Effect.h>

#include "../test/test_harness.h"
#include "bench_harness.h"

#include <cstddef>
#include <cstdint>
#include <utility>

namespace bench::recorded {

// The ops of one iteration, unless the program names another count, and the most of them.
inline constexpr std::uint32_t kPeriod = 60000;
inline constexpr std::uint32_t kMostPeriod = 100000;
inline constexpr std::uint32_t kRecords = 4;

enum class Marks : std::uint8_t {
    none,
    // The program marks the start of each iteration, as the step of an optimizer does.
    each_iteration,
};

// The moments at which the program gives its ops.
//   on_a_beat   one op at each step of the clock.  A stage that comes back after a fixed time can
//               meet such a beat again and again, or never
//   spread      each op at a place of its own in its step, from a fixed seed
enum class Moments : std::uint8_t {
    on_a_beat,
    spread,
};

// The moment at which the time of a record ends.
//   stored     its stores are in the cache.  The time holds the wait for each line of another core
//   executed   each of its instructions is done, and its stores can still wait in the store buffer.
//              A program pays this time, because its own work goes on beside them
enum class RecordEnd : std::uint8_t {
    stored,
    executed,
};

struct Program {
    std::uint32_t iterations = 1;
    // The ops of one iteration, at most kMostPeriod.
    std::uint32_t period = kPeriod;
    std::uint32_t nanos_of_one_op = 1000;
    Moments moments = Moments::on_a_beat;
    Marks marks = Marks::none;
    RecordEnd end = RecordEnd::stored;
    // The bench keeps the time of one op in so many ones.
    std::uint32_t ops_of_one_sample = 1;
    // The longest pause of the program at a full buffer.  With zero, the recorder loses ops in
    // place of a pause, and the outcome counts them.
    crucible::RecordPauses::Time longest_pause = crucible::RecordPauses::kPresetLongest;
};

// A word whose bits depend on each bit of the input.
[[nodiscard]] inline std::uint64_t mix(std::uint64_t word) noexcept {
    word = (word ^ (word >> 30)) * 0xBF58476D1CE4E5B9ULL;
    word = (word ^ (word >> 27)) * 0x94D049BB133111EBULL;
    return word ^ (word >> 31);
}

// The steps of a loop: a new storage for each op, read by three of the next fifty.
[[nodiscard]] inline crucible::TensorMeta output_of(std::uint64_t place) noexcept {
    crucible::TensorMeta meta{};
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
using Outputs = ::fixy::HeapArray<crucible::TensorMeta>;

[[nodiscard]] inline Outputs make_outputs() noexcept {
    return ::fixy::mint_heap_array_with<crucible::TensorMeta>(
        ::foundation::effects::testing::test().alloc, ::fixy::HeapCount<crucible::TensorMeta>::constant<kMostPeriod>(),
        [](std::size_t place) noexcept { return output_of(place); });
}

// The record of the storage that the op at place makes in an iteration.  Each iteration has new
// addresses and new generations.
[[nodiscard]] inline crucible::TensorMeta record_of(Outputs const& outputs, std::uint32_t iteration,
                                                    std::uint32_t place) noexcept {
    crucible::TensorMeta meta = *outputs.get(place).expect("a place of the loop");
    std::uint64_t const number = std::uint64_t{iteration} * kMostPeriod + place + 1;
    meta.data_ptr = crucible::mint_synthetic_data_ptr(crucible::SyntheticAddress{number << 20});
    meta.storage_generation = crucible::StorageGeneration::known(
        crucible::AllocationCount{::fixy::narrow<std::uint32_t>(number).expect("a run has fewer storages")});
    return meta;
}

// What a run lost, the segments of the metadata log that it met with no pages, the times of its
// records in ns, and the time that the program took for one op.
struct Outcome {
    std::uint64_t refused_by_the_ring = 0;
    std::uint64_t refused_by_the_log = 0;
    std::uint64_t late_segments = 0;
    double program_nanos = 0.0;
    ::fixy::HeapArray<double> record_nanos{};

    [[nodiscard]] bool has_loss() const noexcept { return refused_by_the_ring + refused_by_the_log != 0; }
    // True when the program recorded its ops at the pace, within one hundredth.
    [[nodiscard]] bool has_reached(std::uint32_t pace) const noexcept {
        return program_nanos <= static_cast<double>(pace) * 1.01;
    }
};

// The moment of an op in steps of the pace from the start of the run.
[[nodiscard]] inline double step_of(std::uint32_t op, Moments moments) noexcept {
    if (moments == Moments::on_a_beat) return static_cast<double>(op);
    constexpr double kPartOfOne = 0x1p-53;
    return static_cast<double>(op) + static_cast<double>(mix(op + 0x9E3779B97F4A7C15ULL) >> 11) * kPartOfOne;
}

// Runs the program on the calling thread, and the stages of its pipeline on the cores of the mask.
[[nodiscard]] inline Outcome run_program(::fixy::AffinityMask const& pipeline_cores, Outputs const& outputs,
                                         Program const& program) {
    crucible::Vigil vigil = bench::run_on_cores(pipeline_cores, [&program] {
        crucible::Vigil::Config config{};
        config.longest_pause = program.longest_pause;
        return crucible::mint_vigil(::fixy::InitLoadCtx{::foundation::effects::testing::init()}, std::move(config));
    });
    ::fixy::TestRunnerCtx const waiter{::foundation::effects::testing::test()};
    vigil.flush(waiter).expect("the pipeline of the bench runs");
    CRUCIBLE_BENCH_CHECK(program.period <= kMostPeriod && "the loop has more ops than outputs");
    std::uint32_t const ops = program.period * program.iterations;
    Outcome outcome{};
    outcome.record_nanos = ::fixy::mint_heap_array(
        ::foundation::effects::testing::test().alloc,
        ::fixy::HeapCount<double>::expect_fits((ops + program.ops_of_one_sample - 1) / program.ops_of_one_sample,
                                               "the samples of a run fit in the memory"),
        0.0);
    double const cycles_of_one_op = static_cast<double>(program.nanos_of_one_op) / bench::Timer::ns_per_cycle();
    std::uint64_t const start = bench::rdtsc_start();
    std::uint32_t op = 0;
    for (std::uint32_t iteration = 0; iteration < program.iterations; ++iteration) {
        if (program.marks == Marks::each_iteration) {
            crucible::VigilFgCtx const fg = vigil.mint_producer_context();
            vigil.mark_iteration_entry(fg);
            static_cast<void>(vigil.take_entry_marks(fg));
        }
        for (std::uint32_t place = 0; place < program.period; ++place) {
            ::fixy::FixedArray<crucible::TensorMeta, kRecords> records{};
            for (auto const index : records.indices()) {
                std::uint32_t const back =
                    index.raw() + 1 == kRecords
                        ? 0U
                        : ::fixy::wrapping_narrow<std::uint32_t>(1 + mix(place * 31ULL + index.raw()) % 50);
                records.set(index, record_of(outputs, iteration, place < back ? place : place - back));
            }
            crucible::TraceRing::Entry entry{};
            entry.schema_hash = crucible::SchemaHash{0x1000ULL + place};
            entry.shape_hash = crucible::ShapeHash{0x90000ULL + place};
            entry.num_inputs = kRecords - 1;
            entry.num_outputs = 1;
            std::uint64_t taken = 0;
            static_cast<void>(crucible::test::with_synthetic_op(
                entry, records, kRecords, [&vigil, &taken, &program](crucible::ValidatedOp const& valid) noexcept {
                    std::uint64_t const from = bench::rdtsc_start();
                    bool const is_taken = vigil.record_op(valid);
                    // The fence of rdtsc_start waits for the instructions before it and not for their stores.
                    taken = (program.end == RecordEnd::stored ? bench::rdtsc_end() : bench::rdtsc_start()) - from;
                    return is_taken;
                }));
            if (op % program.ops_of_one_sample == 0)
                outcome.record_nanos.set(op / program.ops_of_one_sample,
                                         static_cast<double>(taken) * bench::Timer::ns_per_cycle());
            ++op;
            std::uint64_t const next =
                start + ::fixy::saturating_narrow<std::uint64_t>(step_of(op, program.moments) * cycles_of_one_op);
            while (bench::rdtsc_start() < next)
                CRUCIBLE_SPIN_PAUSE;
        }
    }
    outcome.program_nanos =
        static_cast<double>(bench::rdtsc_start() - start) * bench::Timer::ns_per_cycle() / static_cast<double>(ops);
    vigil.flush(waiter).expect("the pipeline of the bench runs");
    outcome.refused_by_the_ring = vigil.ring_drops();
    auto const figures = vigil.meta_log_figures();
    outcome.refused_by_the_log = figures.refused_ops;
    outcome.late_segments = figures.late_segments;
    return outcome;
}

}  // namespace bench::recorded
