// The build of a trace at the two bounds of the source of an input: the ports of an op,
// and the ops of a trace.
//
// A StorageSource names the op that gives a storage and the output port of that op.  The
// two fields have their widths, so an op has at most kMaxOpInputs inputs and
// kMaxOpOutputs outputs, and a region has at most StorageSource::MOST_OPS ops.  The build
// gives the right source for each port up to the last one, and it refuses a longer trace.
//
// Each build here runs on a thread that runs no pipeline, so the test gives it the ops of
// one trace with no ring.

#include <crucible/BackgroundThread.h>
#include <crucible/MetaLog.h>
#include <crucible/SchemaTable.h>
#include <crucible/CKernel.h>
#include <crucible/TensorMeta.h>
#include <crucible/TraceGraph.h>
#include <crucible/TraceRing.h>
#include <crucible/Types.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/effects/Effect.h>

#include "trace_rig.h"

#include <cstdint>
#include <utility>

namespace {

using crucible::BackgroundThread;
using crucible::MetaIndex;
using crucible::OpIndex;
using crucible::StorageSource;
using crucible::TensorMeta;
using crucible::TraceRing;
using crucible::test::RigLog;

constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};
constexpr ::foundation::effects::Alloc kAlloc = ::foundation::effects::testing::test().alloc;

// The most ports of each side of an op.
constexpr uint16_t kMostPorts = crucible::kMaxOpInputs;
static_assert(crucible::kMaxOpOutputs == kMostPorts);

// The entry of the op at a position, with its counts of records.
[[nodiscard]] TraceRing::Entry entry_of(std::size_t position, uint16_t inputs, uint16_t outputs) noexcept {
    TraceRing::Entry entry{};
    entry.schema_hash = crucible::SchemaHash{0x7000ULL + position};
    entry.shape_hash = crucible::ShapeHash{0x8000ULL + position};
    entry.num_inputs = inputs;
    entry.num_outputs = outputs;
    return entry;
}

// The ops of a trace, with the entry and the first record of each position.  O(count).
template <class EntryOf, class FirstOf>
[[nodiscard]] crucible::TraceOpColumns make_ops(size_t count, EntryOf give_entry, FirstOf give_first) noexcept {
    return ::fixy::mint_heap_columns(
        kAlloc, ::fixy::ElementCount{count}, give_entry, give_first,
        [](std::size_t /*position*/) noexcept { return crucible::ScopeHash{}; },
        [](std::size_t /*position*/) noexcept { return crucible::CallsiteHash{}; },
        [](std::size_t /*position*/) noexcept { return crucible::OpDepth{}; },
        [](std::size_t /*position*/) noexcept { return crucible::OpTail{}; });
}

// Builds the trace of the ops from the log, and gives the result to the check while the
// graph of the build lives.
template <class Check>
void check_build(RigLog& metalog, crucible::TraceOpColumns const& ops, Check check) noexcept {
    crucible::test::RigRing ring{};
    crucible::with_background_thread(
        kAlloc, ring.side(), metalog.side(), {.limits = crucible::PipelineLimits{}},
        [&metalog, &ops, &check](BackgroundThread const& /*bt*/, auto stopped) noexcept {
            const crucible::MetaLogConsumerView log = metalog.view();
            crucible::FoldableNumericsHash const numerics = stopped.numerics();
            crucible::TraceScratch scratch{::fixy::ByteCount{size_t{1} << 20}};
            const auto build = [&ops, &check, log, numerics,
                                &scratch](BackgroundThread::TraceBuildState& state) noexcept {
                scratch.arena.with_epoch<crucible::TraceGraphPlan>(
                    [&ops, &check, &state, log, numerics](crucible::TraceScratch::Epoch& epoch,
                                                          crucible::TraceGraphSlot graph_slot) noexcept {
                        check(BackgroundThread::build_trace_from(state, log, kAlloc,
                                                                 ::foundation::effects::testing::test().block, epoch,
                                                                 std::move(graph_slot), ops.view(), {}, numerics));
                    });
            };
            stopped.with_trace_build_state(build);
        });
}

// The storage of each record of two ops.  The first op gives each of its outputs on a
// storage of its own.  The second one reads them in the other order, and it gives as
// many outputs on other storages.
[[nodiscard]] uint32_t storage_of_record(std::size_t position) noexcept {
    const uint32_t record = ::fixy::narrow<uint32_t>(position).expect("the records of the two ops fit 32 bits");
    return record / kMostPorts == 1 ? 2U * kMostPorts - 1 - record : record;
}

// Each input of an op with the most ports names the output that it reads, in its
// source and in its edge, up to the last port of each op.
void test_widest_ops_name_each_port() {
    RigLog metalog{};
    // The address of each storage is past the bytes of the one before it.
    const ::fixy::HeapArray<TensorMeta> records = ::fixy::mint_heap_array_with<TensorMeta>(
        kAlloc, ::fixy::HeapCount<TensorMeta>::constant<size_t{3} * kMostPorts>(), [](std::size_t position) noexcept {
            return crucible::test::synthetic_meta(
                crucible::SyntheticAddress{(uint64_t{storage_of_record(position)} + 1) << 24});
        });
    const MetaIndex first = metalog.append_metas(records.view());
    CRUCIBLE_TEST_ASSERT(kTest, first.is_valid());
    const crucible::TraceOpColumns ops = make_ops(
        2, [](std::size_t position) noexcept { return entry_of(position, position == 0 ? 0 : kMostPorts, kMostPorts); },
        [first](std::size_t position) noexcept { return position == 0 ? first : MetaIndex{first.raw() + kMostPorts}; });
    check_build(metalog, ops, [](BackgroundThread::TraceBuild build) noexcept {
        const crucible::BuiltTrace built = std::move(build).expect("two ops with the most ports build");
        const ::fixy::View<crucible::TraceEntry const> region_ops = built.region.ops();
        const auto sources = region_ops.get(1).expect("the region holds two ops")->input_sources();
        const ::fixy::View<const crucible::Edge> edges = built.graph->fwd_of(OpIndex{0});
        CRUCIBLE_TEST_ASSERT(kTest, sources.size() == kMostPorts && edges.size() == kMostPorts);
        for (uint32_t port = 0; port < kMostPorts; ++port) {
            const auto given = ::fixy::narrow<uint16_t>(kMostPorts - 1 - port).expect("a port fits 16 bits");
            const auto read = ::fixy::narrow<uint16_t>(port).expect("a port fits 16 bits");
            CRUCIBLE_TEST_ASSERT(kTest, *sources.get(port).expect("the op has this input")
                                            == StorageSource::of_output(OpIndex{0}, given));
            CRUCIBLE_TEST_ASSERT(kTest, edges.get(port).expect("each input gives an edge")->link
                                            == crucible::EdgeLink::of(given, read, crucible::EdgeKind::DATA_FLOW));
        }
    });
    ::fixy::check::pass(kTest, "  test_widest_ops_name_each_port: PASSED\n");
}

// A trace of as many ops as a source names builds, and the build refuses one op more
// with the reason of its own.
void test_most_ops_of_a_trace() {
    constexpr size_t kMostOps = StorageSource::MOST_OPS;
    RigLog metalog{};
    const auto make_ops_with_no_tensor = [](size_t count) noexcept {
        return make_ops(
            count, [](std::size_t position) noexcept { return entry_of(position, 0, 0); },
            [](std::size_t /*position*/) noexcept { return MetaIndex::none(); });
    };
    check_build(metalog, make_ops_with_no_tensor(kMostOps), [](BackgroundThread::TraceBuild build) noexcept {
        const crucible::BuiltTrace built = std::move(build).expect("the most ops of a trace build");
        CRUCIBLE_TEST_ASSERT(kTest, built.region.ops().size() == kMostOps);
    });
    check_build(metalog, make_ops_with_no_tensor(kMostOps + 1), [](BackgroundThread::TraceBuild build) noexcept {
        CRUCIBLE_TEST_ASSERT(kTest, build.err().expect("one op past the most ops refuses the build")
                                        == BackgroundThread::BuildRefusal::OpsPastTheSources);
    });
    ::fixy::check::pass(kTest, "  test_most_ops_of_a_trace: PASSED\n");
}

}  // namespace

int main() {
    ::fixy::report(::fixy::Sink::Out, "test_background_thread_widest_ops:\n");
    // The classification of a build reads the global tables, which a start of a pipeline seals.
    crucible::global_schema_table.seal(kTest);
    crucible::global_ckernel_table.seal(kTest);
    test_widest_ops_name_each_port();
    test_most_ops_of_a_trace();
    ::fixy::check::pass(kTest, "test_background_thread_widest_ops: all tests passed\n");
    return 0;
}
