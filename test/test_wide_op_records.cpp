// The records of an op with more tensors than a frame holds (crucible/OpRecords.h), and
// its way through the Vigil (add_wide_record, dispatch_wide_op).
//
//   - A run holds each record of its op in order, for counts past 32, 64 and 128, and up to
//     the last port of each side.  A tensor past the last port leaves the run as it is.
//   - The runs of nested ops are a stack.  A run keeps its records while a run inside of it
//     grows the block and ends.  One wide op more than the most open ones gets no run.
//   - The block ends with the last run.
//   - A region holds each record of a wide op, and an equal iteration replays.
//   - A nest that closes with no dispatch ends the run of its op and gives the opaque op.
//   - Wide ops ask the drain stage for the ops of the ring at a fixed count of records.
//
// test_vigil_refused_memory.cpp holds the case of a host that refuses the block of a run, and
// test_background_thread_held_records.cpp the one of an op with the most records beside the
// ops that the detect stage holds.

#include <crucible/OpRecords.h>
#include <crucible/Vigil.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/Quarantine.h>
#include <foundation/effects/Effect.h>

#include "vigil_harness.h"

#include <cstddef>
#include <cstdint>

namespace {

using crucible::OpDepth;
using crucible::OpRecordCounts;
using crucible::RecordSide;
using crucible::TensorMeta;
using crucible::TraceRing;
using crucible::Vigil;
using crucible::WideRecords;
using Added = WideRecords::Added;

constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};
constexpr ::foundation::effects::Alloc kAlloc = ::foundation::effects::testing::test().alloc;

// The record of a tensor whose storage has the offset number, so a reader knows the record.  Each number has an
// address of its own, so the outputs of an op get slots, and a region of the ops gets a plan.
[[nodiscard]] TensorMeta numbered(std::uint32_t number) noexcept {
    const ::fixy::FixedArray<crucible::TensorDim, 1> sizes{crucible::tensor_dim(4)};
    TensorMeta meta{};
    meta.set_shape(crucible::contiguous_tensor_shape(crucible::TensorSizes{sizes.view()}).expect("a shape of rank 1"));
    meta.dtype = crucible::ScalarType::Float;
    meta.device_type = crucible::DeviceType::CPU;
    meta.device_idx = 0;
    meta.layout = crucible::Layout::Strided;
    meta.storage_offset = std::int64_t{number};
    meta.data_ptr = crucible::mint_synthetic_data_ptr(
        crucible::SyntheticAddress{std::uint64_t{0x10000000} + std::uint64_t{number} * 0x10000});
    return meta;
}

// True when the records carry the numbers from first on, in order.  The address tells the
// number 0 apart from a slot that no code wrote.
[[nodiscard]] bool holds_numbers(::fixy::View<const TensorMeta> records, std::uint32_t first) noexcept {
    for (TensorMeta const& record : records) {
        const TensorMeta expected = numbered(first++);
        if (record.storage_offset != expected.storage_offset || record.data_ptr != expected.data_ptr) return false;
    }
    return true;
}

constexpr OpDepth depth_of(std::uint16_t depth) noexcept { return OpDepth{depth}; }

// Adds count records of a side to the run of an op with no held record, with the numbers from first on.
void add_run(WideRecords& wide, OpDepth depth, RecordSide side, std::uint32_t count, std::uint32_t first) noexcept {
    for (std::uint32_t number = first; number < first + count; ++number)
        CRUCIBLE_TEST_ASSERT(kTest, wide.add(kAlloc, depth, side, numbered(number), {}, {}) == Added::kept);
}

// Each record of a run is in its place, when the first ones come from a frame.
void test_a_run_holds_each_record_in_order() {
    constexpr std::uint32_t kHeld = 32;
    const ::fixy::HeapArray<TensorMeta> held = ::fixy::mint_heap_array_with<TensorMeta>(
        kAlloc, ::fixy::HeapCount<TensorMeta>::constant<kHeld>(), [](std::size_t position) noexcept {
            return numbered(::fixy::narrow<std::uint32_t>(position).expect("a frame has few slots"));
        });
    constexpr ::fixy::FixedArray<std::uint32_t, 5> kInputs{33, 65, 129, crucible::kMaxOpInputs - 1,
                                                           crucible::kMaxOpInputs};
    for (std::uint32_t const inputs : kInputs) {
        WideRecords wide{};
        CRUCIBLE_TEST_ASSERT(kTest, !wide.has_run(depth_of(0)) && wide.room() == 0);
        for (std::uint32_t number = kHeld; number < inputs; ++number)
            CRUCIBLE_TEST_ASSERT(kTest, wide.add(kAlloc, depth_of(0), RecordSide::input, numbered(number), held.view(),
                                                 OpRecordCounts{.inputs = kHeld})
                                            == Added::kept);
        add_run(wide, depth_of(0), RecordSide::output, crucible::kMaxOpOutputs, inputs);
        const OpRecordCounts counts = wide.counts(depth_of(0));
        CRUCIBLE_TEST_ASSERT(kTest, counts.inputs == inputs && counts.outputs == crucible::kMaxOpOutputs);
        CRUCIBLE_TEST_ASSERT(kTest, wide.inputs(depth_of(0)).size() == inputs);
        const bool is_whole =
            wide.with_last_run(depth_of(0), [inputs](crucible::OpRecordBlock const& records) noexcept {
                return records.view().size() == inputs + crucible::kMaxOpOutputs && holds_numbers(records.view(), 0);
            });
        CRUCIBLE_TEST_ASSERT(kTest, is_whole && !wide.has_run(depth_of(0)) && wide.room() == 0);
    }
    ::fixy::check::pass(kTest, "  test_a_run_holds_each_record_in_order: PASSED\n");
}

// A frame that is full of inputs and outputs gives both to the run.
void test_a_run_takes_the_outputs_of_its_frame() {
    WideRecords wide{};
    const ::fixy::FixedArray<TensorMeta, 3> held{numbered(0), numbered(1), numbered(2)};
    const OpRecordCounts counts{.inputs = 1, .outputs = 2};
    CRUCIBLE_TEST_ASSERT(kTest, wide.add(kAlloc, depth_of(0), RecordSide::output, numbered(3), held.view(), counts)
                                    == Added::kept);
    CRUCIBLE_TEST_ASSERT(kTest, wide.counts(depth_of(0)).inputs == 1 && wide.counts(depth_of(0)).outputs == 3);
    CRUCIBLE_TEST_ASSERT(kTest, wide.with_last_run(depth_of(0), [](crucible::OpRecordBlock const& records) noexcept {
        return records.view().size() == 4 && holds_numbers(records.view(), 0);
    }));
    ::fixy::check::pass(kTest, "  test_a_run_takes_the_outputs_of_its_frame: PASSED\n");
}

void test_a_tensor_past_the_ports_leaves_the_run() {
    WideRecords wide{};
    add_run(wide, depth_of(0), RecordSide::input, crucible::kMaxOpInputs, 0);
    CRUCIBLE_TEST_ASSERT(kTest, wide.add(kAlloc, depth_of(0), RecordSide::input, numbered(9), {}, {})
                                    == Added::past_the_ports);
    add_run(wide, depth_of(0), RecordSide::output, crucible::kMaxOpOutputs, crucible::kMaxOpInputs);
    CRUCIBLE_TEST_ASSERT(kTest, wide.add(kAlloc, depth_of(0), RecordSide::output, numbered(9), {}, {})
                                    == Added::past_the_ports);
    CRUCIBLE_TEST_ASSERT(kTest, wide.with_last_run(depth_of(0), [](crucible::OpRecordBlock const& records) noexcept {
        return records.view().size() == crucible::kMaxOpRecords && holds_numbers(records.view(), 0);
    }));
    ::fixy::check::pass(kTest, "  test_a_tensor_past_the_ports_leaves_the_run: PASSED\n");
}

// An op runs a wide op between its inputs and its outputs, and that one raises inside of its own.
void test_a_nested_run_keeps_the_run_around_it() {
    WideRecords wide{};
    add_run(wide, depth_of(0), RecordSide::input, 40, 0);
    add_run(wide, depth_of(2), RecordSide::input, 500, 1000);
    CRUCIBLE_TEST_ASSERT(kTest, wide.has_run(depth_of(2)) && !wide.has_run(depth_of(0)));
    add_run(wide, depth_of(3), RecordSide::input, 3000, 2000);
    // The op of depth 3 raised, and the next record of depth 2 ends its run.
    add_run(wide, depth_of(2), RecordSide::output, 2, 1500);
    CRUCIBLE_TEST_ASSERT(kTest, wide.with_last_run(depth_of(2), [](crucible::OpRecordBlock const& records) noexcept {
        return records.view().size() == 502 && holds_numbers(records.view(), 1000);
    }));
    add_run(wide, depth_of(0), RecordSide::output, 40, 40);
    CRUCIBLE_TEST_ASSERT(kTest, wide.with_last_run(depth_of(0), [](crucible::OpRecordBlock const& records) noexcept {
        return records.view().size() == 80 && holds_numbers(records.view(), 0);
    }));
    CRUCIBLE_TEST_ASSERT(kTest, wide.room() == 0);
    ::fixy::check::pass(kTest, "  test_a_nested_run_keeps_the_run_around_it: PASSED\n");
}

void test_one_wide_op_more_than_the_most_gets_no_run() {
    WideRecords wide{};
    constexpr auto kMost = ::fixy::narrow<std::uint16_t>(WideRecords::kMostRuns).expect("few runs");
    for (std::uint16_t depth = 0; depth < kMost; ++depth)
        add_run(wide, depth_of(depth), RecordSide::input, 33, 100 * std::uint32_t{depth});
    CRUCIBLE_TEST_ASSERT(kTest,
                         wide.add(kAlloc, depth_of(kMost), RecordSide::input, numbered(9), {}, {}) == Added::refused);
    CRUCIBLE_TEST_ASSERT(kTest, !wide.has_run(depth_of(kMost)));
    for (std::uint16_t depth = kMost; depth > 0;) {
        --depth;
        const std::uint32_t first = 100 * std::uint32_t{depth};
        CRUCIBLE_TEST_ASSERT(
            kTest, wide.with_last_run(depth_of(depth), [first](crucible::OpRecordBlock const& records) noexcept {
                return records.view().size() == 33 && holds_numbers(records.view(), first);
            }));
    }
    CRUCIBLE_TEST_ASSERT(kTest, wide.room() == 0);
    ::fixy::check::pass(kTest, "  test_one_wide_op_more_than_the_most_gets_no_run: PASSED\n");
}

// The ops of one iteration of the model, and the place of the wide op in it.
constexpr std::uint32_t kOps = 8;
constexpr std::uint32_t kWidePlace = 3;

// The entry of the op at a place of the iteration.
[[nodiscard]] TraceRing::Entry entry_at(std::uint32_t place, OpRecordCounts counts) noexcept {
    TraceRing::Entry entry{};
    entry.schema_hash = crucible::SchemaHash{0x500 + std::uint64_t{place}};
    entry.shape_hash = crucible::ShapeHash{0x600 + std::uint64_t{place}};
    entry.num_inputs = counts.inputs;
    entry.num_outputs = counts.outputs;
    return entry;
}

// Gives a wide op to the Vigil as a recording path does, with the numbers of its records from zero on.
crucible::DispatchResult dispatch_wide(Vigil& vigil, std::uint32_t place, OpRecordCounts counts) {
    return vigil.with_op_nest([place, counts](crucible::VigilOpNest const& nest) {
        for (std::uint32_t number = 0; number < counts.total(); ++number) {
            const RecordSide side = number < counts.inputs ? RecordSide::input : RecordSide::output;
            CRUCIBLE_TEST_ASSERT(
                kTest, nest.vigil()->add_wide_record(nest.context(), nest.depth(), side, numbered(number), {}, {})
                           == Added::kept);
        }
        static_cast<void>(nest.vigil()->take_entry_marks(nest.context()));
        return nest.vigil()->dispatch_wide_op(nest.context(), entry_at(place, counts), {}, nest.depth());
    });
}

// Runs the ops of one iteration from the first place up to end, and gives the count of the replayed ones.
std::uint32_t run_iteration(Vigil& vigil, OpRecordCounts wide_counts, std::uint32_t end = kOps) {
    std::uint32_t replayed = 0;
    for (std::uint32_t place = 0; place < end; ++place) {
        const ::fixy::FixedArray<TensorMeta, 1> output{numbered(0)};
        const crucible::DispatchResult result =
            place == kWidePlace ? dispatch_wide(vigil, place, wide_counts)
                                : crucible::test::dispatch_synthetic(vigil, entry_at(place, {.outputs = 1}), output, 1);
        if (result.is_compiled()) ++replayed;
    }
    return replayed;
}

void test_a_region_holds_each_record_of_a_wide_op(OpRecordCounts counts) {
    Vigil vigil = crucible::mint_vigil(::fixy::InitLoadCtx{::foundation::effects::testing::init()}, {});
    for (std::uint32_t iteration = 0; iteration < 2; ++iteration)
        CRUCIBLE_TEST_ASSERT(kTest, run_iteration(vigil, counts) == 0);
    // The detector reports the second iteration after the first ops of the third one.
    CRUCIBLE_TEST_ASSERT(kTest, run_iteration(vigil, counts, Vigil::ALIGNMENT_K) == 0);
    crucible::test::flush_and_wait_region_published(kTest, vigil);
    // The third iteration breaks off, so the next one aligns at its first ops.
    const std::uint32_t replayed = run_iteration(vigil, counts);
    CRUCIBLE_TEST_ASSERT(kTest, replayed == kOps - Vigil::ALIGNMENT_K && vigil.is_compiled());
    const bool is_whole = vigil
                              .with_active_region(vigil.mint_producer_context(),
                                                  [counts](crucible::RegionNode const& region) noexcept {
                                                      crucible::TraceEntry const& wide = region.op_at(kWidePlace);
                                                      return wide.input_metas().size() == counts.inputs
                                                          && wide.output_metas().size() == counts.outputs
                                                          && holds_numbers(wide.input_metas(), 0)
                                                          && holds_numbers(wide.output_metas(), counts.inputs);
                                                  })
                              .value_or(false);
    CRUCIBLE_TEST_ASSERT(kTest, is_whole && "the region holds the records of the wide op");
    // Four iterations of the widest op have more records than an ask of the drain stage needs.  A
    // replayed op puts none into the log, so it asks for nothing.
    const std::uint64_t asks = vigil.drain_asks();
    for (std::uint32_t iteration = 0; iteration < 4; ++iteration)
        CRUCIBLE_TEST_ASSERT(kTest, run_iteration(vigil, counts) == kOps && "an equal iteration replays each op");
    CRUCIBLE_TEST_ASSERT(kTest, vigil.drain_asks() == asks && "a replayed op asks the drain stage");
    CRUCIBLE_TEST_ASSERT(kTest, vigil.diverged_count() == 0);
    ::fixy::check::pass(kTest, "  a region with {} inputs and {} outputs: PASSED\n", counts.inputs, counts.outputs);
}

// An op with a run whose nest closes before its dispatch, as when the op raises.
void test_a_nest_with_no_dispatch_ends_its_run() {
    Vigil vigil = crucible::mint_vigil(::fixy::InitLoadCtx{::foundation::effects::testing::init()}, {});
    const std::uint64_t before = vigil.ring_total_produced();
    vigil.with_op_nest([](crucible::VigilOpNest const& nest) {
        for (std::uint32_t number = 0; number < 200; ++number)
            CRUCIBLE_TEST_ASSERT(kTest, nest.vigil()->add_wide_record(nest.context(), nest.depth(), RecordSide::input,
                                                                      numbered(number), {}, {})
                                            == Added::kept);
        CRUCIBLE_TEST_ASSERT(kTest, nest.record_stack().wide_records().has_run(nest.depth()));
    });
    crucible::OpRecordStack const& stack = vigil.op_record_stack(vigil.mint_producer_context());
    CRUCIBLE_TEST_ASSERT(kTest, stack.wide_records().room() == 0);
    CRUCIBLE_TEST_ASSERT(kTest, vigil.ring_total_produced() == before + 1 && "the opaque op stands for the op");
    CRUCIBLE_TEST_ASSERT(kTest, vigil.meta_log_total_produced().raw() == 0);
    ::fixy::check::pass(kTest, "  test_a_nest_with_no_dispatch_ends_its_run: PASSED\n");
}

// The ops of one wait of the drain fill a bounded part of the log only while each wide op counts for the ask.
void test_wide_ops_ask_the_drain_stage() {
    Vigil vigil = crucible::mint_vigil(::fixy::InitLoadCtx{::foundation::effects::testing::init()}, {});
    constexpr OpRecordCounts kCounts{.inputs = 1000, .outputs = 24};
    constexpr std::uint64_t kOpsOfAnAsk = crucible::BackgroundThread::kRecordsOfAnAsk / kCounts.total();
    static_assert(kOpsOfAnAsk * kCounts.total() == crucible::BackgroundThread::kRecordsOfAnAsk);
    const std::uint64_t before = vigil.drain_asks();
    for (std::uint32_t op = 1; op < kOpsOfAnAsk; ++op)
        static_cast<void>(dispatch_wide(vigil, op, kCounts));
    CRUCIBLE_TEST_ASSERT(kTest, vigil.drain_asks() == before);
    static_cast<void>(dispatch_wide(vigil, 0, kCounts));
    CRUCIBLE_TEST_ASSERT(kTest, vigil.drain_asks() == before + 1);
    for (std::uint32_t op = 0; op < kOpsOfAnAsk; ++op)
        static_cast<void>(dispatch_wide(vigil, op, kCounts));
    CRUCIBLE_TEST_ASSERT(kTest, vigil.drain_asks() == before + 2);
    ::fixy::check::pass(kTest, "  test_wide_ops_ask_the_drain_stage: PASSED\n");
}

}  // namespace

int main() {
    test_a_run_holds_each_record_in_order();
    test_a_run_takes_the_outputs_of_its_frame();
    test_a_tensor_past_the_ports_leaves_the_run();
    test_a_nested_run_keeps_the_run_around_it();
    test_one_wide_op_more_than_the_most_gets_no_run();
    test_a_region_holds_each_record_of_a_wide_op({.inputs = 33, .outputs = 1});
    test_a_region_holds_each_record_of_a_wide_op({.inputs = 1, .outputs = 65});
    test_a_region_holds_each_record_of_a_wide_op(
        {.inputs = crucible::kMaxOpInputs, .outputs = crucible::kMaxOpOutputs});
    test_a_nest_with_no_dispatch_ends_its_run();
    test_wide_ops_ask_the_drain_stage();
    ::fixy::check::pass(kTest, "test_wide_op_records: PASS\n");
    return 0;
}
