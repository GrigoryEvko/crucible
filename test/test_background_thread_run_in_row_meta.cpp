// The release of the metadata log in test_background_thread_run_in_row, and
// the copy of its records that a built graph holds.
//
// The foreground appends the tensor metadata of each op to the metadata log.
// Each message to the build stage carries a release floor: the oldest record
// that a later work can hold.  The build stage stores the floor of each message
// that it receives (crucible/CopiedFloors.h).  The publish stage moves the tail
// to that floor, and it is the one thread that writes the tail.  The publish of
// a region and a build that meets an overflow move no tail.

#include "background_thread_run_in_row.h"
#include "trace_rig.h"

#include <crucible/BackgroundThread.h>
#include <crucible/CKernel.h>
#include <crucible/IterationDetector.h>
#include <crucible/SchemaTable.h>
#include <crucible/TensorMeta.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/os/ThreadTasks.h>
#include <foundation/effects/Effect.h>

#include <atomic>
#include <bit>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <functional>
#include <memory>

namespace {

using Bytes = ::fixy::Quantity<::fixy::unit::Byte, size_t>;

// The plans of an epoch that builds two and three graphs.
using TwoGraphs = ::fixy::EpochPlan<crucible::TraceGraph, crucible::TraceGraph>;
using ThreeGraphs = ::fixy::EpochPlan<crucible::TraceGraph, crucible::TraceGraph, crucible::TraceGraph>;

}  // namespace

using crucible::BackgroundThread;
using crucible::BuiltRegion;
using crucible::MetaIndex;
using crucible::MetaLog;
using crucible::StreamPoint;
using crucible::TraceRing;

namespace meta_rig {
namespace {

// The metadata of one output tensor.  Each op gets a data pointer of its own,
// so the build sees no alias.
[[nodiscard]] crucible::TensorMeta output_meta(uint32_t op) noexcept {
    crucible::TensorMeta meta{};
    meta.set_shape(crucible::vector_tensor_shape(crucible::tensor_dim(64)));
    meta.dtype = crucible::ScalarType::Float;
    meta.device_type = crucible::DeviceType::CPU;
    meta.device_idx = 0;
    meta.layout = crucible::Layout::Strided;
    meta.data_ptr = crucible::external_data_ptr(std::bit_cast<void*>(std::uintptr_t{0x100000} + op * 0x1000ULL));
    return meta;
}

using BuildState = BackgroundThread::TraceBuildState;

// One work item for build_trace_from: the rows of a run of ops.
struct Work {
    static constexpr uint32_t CAPACITY = 8;
    ::fixy::FixedColumns<CAPACITY, TraceRing::Entry, MetaIndex, crucible::ScopeHash, crucible::CallsiteHash,
                         crucible::OpDepth, crucible::OpTail>
        ops{};

    // The graph of the ops of the work, in the slot of the graph of the epoch,
    // with the state of the build of a thread that runs no pipeline
    // (with_trace_build_state).  The build reads the filled rows.
    [[nodiscard]] BackgroundThread::TraceBuild
    build(BackgroundThread::TraceBuildState& state, crucible::MetaLogConsumerView log,
          crucible::FoldableNumericsHash numerics, ::foundation::effects::Alloc alloc,
          crucible::TraceScratch::Epoch& scratch, crucible::TraceGraphSlot graph_slot,
          BackgroundThread::CopyNotice copied = {}) const {
        return BackgroundThread::build_trace_from(state, log, alloc, ::foundation::effects::testing::test().block,
                                                  scratch, std::move(graph_slot), ops.view(), {}, numerics, copied);
    }

    // The region of the work, which the handle of a thread that runs no
    // pipeline builds from the log.
    template <class Stopped>
    [[nodiscard]] BuiltRegion::Parts build_region(Stopped& stopped, crucible::MetaLogConsumerView log) const {
        crucible::FoldableNumericsHash const numerics = stopped.numerics();
        const auto build_in_frame = [this, log, numerics](BuildState& state) noexcept {
            const auto test = ::foundation::effects::testing::test();
            crucible::TraceScratch scratch{Bytes{size_t{1} << 16}};
            ::fixy::Option<BuiltRegion::Parts> built{};
            scratch.arena.with_epoch<crucible::TraceGraphPlan>(
                [this, &state, log, numerics, alloc = test.alloc,
                 &built](crucible::TraceScratch::Epoch& epoch, crucible::TraceGraphSlot graph_slot) noexcept {
                    built = ::fixy::Option<BuiltRegion::Parts>::some(
                        build(state, log, numerics, alloc, epoch, std::move(graph_slot))
                            .expect("the work builds a graph")
                            .region);
                });
            return std::move(built).expect("the epoch built the region");
        };
        return stopped.with_trace_build_state(build_in_frame);
    }

    // Puts the row of one op after the last op.  A work of the test holds at
    // most CAPACITY ops.
    void push_row(TraceRing::Entry const& entry, MetaIndex meta_start, crucible::OpDepth depth) {
        CRUCIBLE_TEST_ASSERT(kTest, ops.append(entry, meta_start, crucible::ScopeHash{}, crucible::CallsiteHash{},
                                               depth, crucible::OpTail{})
                                        .is_ok());
    }

    // The entry of an op with one output tensor.
    [[nodiscard]] static TraceRing::Entry output_entry(uint32_t op) {
        TraceRing::Entry entry{};
        entry.schema_hash = crucible::SchemaHash{0x7000ULL + op};
        entry.shape_hash = crucible::ShapeHash{0x8000ULL + op};
        entry.num_outputs = 1;
        return entry;
    }

    // Appends the metadata of the output tensor of an op to the log, and gives
    // its index.
    [[nodiscard]] static MetaIndex append_output_meta(crucible::test::RigLog& log, uint32_t op) {
        const ::fixy::FixedArray<crucible::TensorMeta, 1> record{output_meta(op)};
        const MetaIndex index = log.append_metas(record.view());
        CRUCIBLE_TEST_ASSERT(kTest, index.is_valid());
        return index;
    }

    // An op with one output tensor, whose metadata goes to the log.  Returns
    // the end of that metadata in the log.
    uint64_t push_op_with_meta(crucible::test::RigLog& log, uint32_t op) {
        const MetaIndex index = append_output_meta(log, op);
        push_row(output_entry(op), index, crucible::OpDepth{});
        return index.raw() + 1;
    }

    // The entry of an op with no tensor and two scalar arguments.
    [[nodiscard]] static TraceRing::Entry scalar_entry(uint32_t op, int64_t first, int64_t second) {
        TraceRing::Entry entry{};
        entry.schema_hash = crucible::SchemaHash{0x7000ULL + op};
        entry.shape_hash = crucible::ShapeHash{0x8000ULL + op};
        entry.num_scalar_args = 2;
        entry.scalar_values.set(::fixy::index<0>(), first);
        entry.scalar_values.set(::fixy::index<1>(), second);
        return entry;
    }

    // An op with no tensor and two scalar arguments, at a depth.  The
    // foreground gives such an op no metadata index.
    void push_op_with_scalars(uint32_t op, int64_t first, int64_t second, crucible::OpDepth depth = {}) {
        push_row(scalar_entry(op, first, second), MetaIndex::none(), depth);
    }

    // An op with one output tensor and no metadata index, as the foreground
    // records it when the log is full.
    void push_op_without_meta(uint32_t op) { push_row(output_entry(op), MetaIndex::none(), crucible::OpDepth{}); }

    // The opaque op of an op that did not reach the Vigil, at the depth of
    // that op, with no tensor, as Vigil::give_opaque_op gives it.
    void push_opaque_op(crucible::OpDepth depth) {
        TraceRing::Entry entry{};
        entry.schema_hash = crucible::kOpaqueOpSchema;
        entry.shape_hash = crucible::ShapeHash{0x8100ULL};
        push_row(entry, MetaIndex::none(), depth);
    }
};

// The kernel classification of a build reads the global tables, which
// start() seals.  These tests build without start(), so they seal here.
void seal_global_tables() {
    crucible::global_schema_table.seal(kTest);
    crucible::global_ckernel_table.seal(kTest);
}

// The bytes of the arena of a built region, and the bytes of the region store
// after the publish of that region.
struct PublishedBytes {
    Bytes built{size_t{0}};
    Bytes stored{size_t{0}};
};

// Makes a thread that runs no pipeline, with a ring of its own, the side of the
// log and the limits, and gives the value of the check of its log, the thread
// and its Stopped handle.
template <class Check>
auto with_idle_thread(crucible::test::RigLog& metalog, crucible::PipelineLimits const& limits, Check check) {
    crucible::test::RigRing ring{};
    return crucible::with_background_thread(
        ::foundation::effects::testing::test().alloc, ring.side(), metalog.side(), {.limits = limits},
        [&metalog, &check](BackgroundThread const& bt, auto stopped) noexcept { return check(metalog, bt, stopped); });
}

// Builds the region of the work from the log, and publishes it into the store
// of a new pipeline that runs no thread.  The store holds no other region, so
// its bytes are the bytes of the arena of the region after the publish.
[[nodiscard]] PublishedBytes publish_one_region(Work const& work, crucible::test::RigLog& metalog) {
    return with_idle_thread(
        metalog, crucible::PipelineLimits{},
        [&work](crucible::test::RigLog& log, BackgroundThread const& /*bt*/, auto& stopped) noexcept {
            BuiltRegion::Parts region = work.build_region(stopped, log.view());
            PublishedBytes bytes{.built = ::fixy::Quantity<::fixy::unit::Byte, size_t>{region.parcel.retained_bytes()}};
            crucible::PlannedRegion planned = test_background_thread_run_in_row::plan_parts(std::move(region));
            stopped.run_on_publish_stage([&](BackgroundThread::PublishStageView& owner,
                                             BackgroundThread::PublishStage const& stage) noexcept {
                test_background_thread_run_in_row::publish_planned(owner, stage, std::move(planned));
                CRUCIBLE_TEST_ASSERT(kTest, owner.region_count(stage) == 1u && "the store holds the published region");
                bytes.stored = owner.region_bytes(stage);
            });
            return bytes;
        });
}

}  // namespace
}  // namespace meta_rig

namespace test_background_thread_run_in_row {

// A build that meets an op with tensors and no metadata index makes no graph.
// It leaves the tail alone, because only the publish stage writes the tail.
template <class Stopped>
static void check_overflow_build_leaves_tail(crucible::test::RigLog& metalog, Stopped& stopped) noexcept {
    using namespace meta_rig;
    const auto test = ::foundation::effects::testing::test();
    // The bodies of the frames and of the epochs capture the log by a const
    // reference, and not the thread.
    const crucible::MetaLogConsumerView log = metalog.view();
    crucible::FoldableNumericsHash const numerics = stopped.numerics();

    Work overflowing;
    (void)overflowing.push_op_with_meta(metalog, 0);
    (void)overflowing.push_op_with_meta(metalog, 1);
    overflowing.push_op_without_meta(2);

    crucible::TraceScratch scratch{Bytes{size_t{1} << 16}};
    const auto expect_overflow = [log, numerics, &test, &scratch](BuildState& state, Work const& work) noexcept {
        scratch.arena.with_epoch<crucible::TraceGraphPlan>(
            [&work, &state, log, numerics, alloc = test.alloc](crucible::TraceScratch::Epoch& epoch,
                                                               crucible::TraceGraphSlot graph_slot) noexcept {
                const BackgroundThread::TraceBuild built =
                    work.build(state, log, numerics, alloc, epoch, std::move(graph_slot));
                CRUCIBLE_TEST_ASSERT(kTest, built.err().expect("the overflow refuses the build")
                                                == BackgroundThread::BuildRefusal::MetaLogOverflow);
            });
    };
    stopped.with_trace_build_state(
        [&expect_overflow, &overflowing](BuildState& state) noexcept { expect_overflow(state, overflowing); });
    CRUCIBLE_TEST_ASSERT(kTest, metalog.total_released() == MetaIndex{0}
                                    && "the build stage moved the tail of the metadata log");

    // The overflow at the first op reads no metadata.
    Work overflowing_at_start;
    overflowing_at_start.push_op_without_meta(3);
    (void)overflowing_at_start.push_op_with_meta(metalog, 4);
    stopped.with_trace_build_state([&expect_overflow, &overflowing_at_start](BuildState& state) noexcept {
        expect_overflow(state, overflowing_at_start);
    });
    CRUCIBLE_TEST_ASSERT(kTest, metalog.total_released() == MetaIndex{0});
}

void test_overflow_build_leaves_tail() {
    meta_rig::seal_global_tables();
    crucible::test::RigLog metalog{};
    meta_rig::with_idle_thread(metalog, crucible::PipelineLimits{},
                               [](crucible::test::RigLog& log, BackgroundThread const& /*bt*/, auto& stopped) noexcept {
                                   check_overflow_build_leaves_tail(log, stopped);
                               });

    ::fixy::check::pass(kTest, "  overflow_build_leaves_tail:                PASSED\n");
}

// A work that holds the opaque op of an op that did not reach the Vigil
// builds: the region holds the opaque op as an op with no tensor.  The same
// work with no opaque op builds too, with another content hash.  The ops hold
// no tensor, so the build reads no metadata log.
template <class Stopped>
static void check_opaque_op_builds(crucible::test::RigLog& metalog, Stopped& stopped) noexcept {
    using namespace meta_rig;
    const auto test = ::foundation::effects::testing::test();
    crucible::TraceScratch scratch{Bytes{size_t{1} << 16}};
    // The build reads no record of this log.
    const crucible::MetaLogConsumerView log = metalog.view();
    crucible::FoldableNumericsHash const numerics = stopped.numerics();

    Work raised;
    raised.push_op_with_scalars(0, 1, 2, crucible::OpDepth{1});
    raised.push_opaque_op(crucible::OpDepth{0});
    raised.push_op_with_scalars(1, 3, 4);

    Work recorded;
    recorded.push_op_with_scalars(0, 1, 2, crucible::OpDepth{1});
    recorded.push_op_with_scalars(1, 3, 4);

    crucible::ContentHash raised_hash{};
    crucible::ContentHash recorded_hash{};
    const auto build = [&raised, &recorded, &raised_hash, &recorded_hash, log, numerics, &test,
                        &scratch](BuildState& state) noexcept {
        scratch.arena.with_epoch<crucible::TraceGraphPlan>(
            [&raised, &raised_hash, &state, log, numerics,
             alloc = test.alloc](crucible::TraceScratch::Epoch& epoch, crucible::TraceGraphSlot graph_slot) noexcept {
                const BuiltRegion region =
                    BuiltRegion{raised.build(state, log, numerics, alloc, epoch, std::move(graph_slot))
                                    .expect("the opaque op builds")
                                    .region};
                CRUCIBLE_TEST_ASSERT(kTest, region.ops().size() == 3
                                                && region.ops().get(1).expect("the region holds op 1")->schema_hash
                                                       == crucible::kOpaqueOpSchema
                                                && "the region holds the opaque op");
                raised_hash = region.content_hash();
            });
        scratch.arena.with_epoch<crucible::TraceGraphPlan>(
            [&recorded, &recorded_hash, &state, log, numerics,
             alloc = test.alloc](crucible::TraceScratch::Epoch& epoch, crucible::TraceGraphSlot graph_slot) noexcept {
                const BuiltRegion region =
                    BuiltRegion{recorded.build(state, log, numerics, alloc, epoch, std::move(graph_slot))
                                    .expect("the work with no opaque op builds")
                                    .region};
                recorded_hash = region.content_hash();
            });
    };
    stopped.with_trace_build_state(build);
    CRUCIBLE_TEST_ASSERT(kTest, raised_hash != recorded_hash && "the opaque op moves the content hash");
}

void test_opaque_op_builds() {
    meta_rig::seal_global_tables();
    crucible::test::RigLog metalog{};
    meta_rig::with_idle_thread(metalog, crucible::PipelineLimits{},
                               [](crucible::test::RigLog& log, BackgroundThread const& /*bt*/, auto& stopped) noexcept {
                                   check_opaque_op_builds(log, stopped);
                               });

    ::fixy::check::pass(kTest, "  opaque_op_builds:                          PASSED\n");
}

// The record path and the trace loader give the metadata of the ops as one
// run in the order of the ops.  A work whose metadata of an op does not start
// where the metadata of the last op ends makes no graph: two ops whose
// metadata changed places, which tile the same run, and a gap.  The build of
// the two swapped ops ended the process before, and the build of a gap read
// each window at its own index.  The same ops in their order build.
template <class Stopped>
static void check_meta_out_of_order_refuses_the_build(crucible::test::RigLog& metalog, Stopped& stopped) noexcept {
    using namespace meta_rig;
    const auto test = ::foundation::effects::testing::test();
    const crucible::MetaLogConsumerView log = metalog.view();
    crucible::FoldableNumericsHash const numerics = stopped.numerics();

    Work in_order;
    (void)in_order.push_op_with_meta(metalog, 0);
    (void)in_order.push_op_with_meta(metalog, 1);

    // The first op of the swapped work starts at the metadata of the second
    // op, and the second op at the metadata of the first.
    Work swapped;
    const MetaIndex first_meta = Work::append_output_meta(metalog, 2);
    const MetaIndex second_meta = Work::append_output_meta(metalog, 3);
    swapped.push_row(Work::output_entry(2), second_meta, crucible::OpDepth{});
    swapped.push_row(Work::output_entry(3), first_meta, crucible::OpDepth{});

    Work with_gap;
    (void)with_gap.push_op_with_meta(metalog, 4);
    const ::fixy::FixedArray<crucible::TensorMeta, 1> skipped{output_meta(5)};
    CRUCIBLE_TEST_ASSERT(kTest, metalog.append_metas(skipped.view()).is_valid());
    (void)with_gap.push_op_with_meta(metalog, 6);

    crucible::TraceScratch scratch{Bytes{size_t{1} << 16}};
    const auto build = [&in_order, &swapped, &with_gap, log, numerics, &test, &scratch](BuildState& state) noexcept {
        scratch.arena.with_epoch<ThreeGraphs>([&in_order, &swapped, &with_gap, &state, log, numerics,
                                               alloc = test.alloc](crucible::TraceScratch::Epoch& epoch,
                                                                   crucible::TraceGraphSlot in_order_slot,
                                                                   crucible::TraceGraphSlot swapped_slot,
                                                                   crucible::TraceGraphSlot gapped_slot) noexcept {
            CRUCIBLE_TEST_ASSERT(kTest,
                                 in_order.build(state, log, numerics, alloc, epoch, std::move(in_order_slot)).is_ok()
                                     && "the ops in their order build");
            const BackgroundThread::TraceBuild refused =
                swapped.build(state, log, numerics, alloc, epoch, std::move(swapped_slot));
            CRUCIBLE_TEST_ASSERT(kTest, refused.err().expect("two ops whose metadata changed places refuse the build")
                                            == BackgroundThread::BuildRefusal::MetaOutOfOrder);
            const BackgroundThread::TraceBuild gapped =
                with_gap.build(state, log, numerics, alloc, epoch, std::move(gapped_slot));
            CRUCIBLE_TEST_ASSERT(kTest, gapped.err().expect("a gap in the metadata refuses the build")
                                            == BackgroundThread::BuildRefusal::MetaOutOfOrder);
        });
    };
    stopped.with_trace_build_state(build);
}

void test_meta_out_of_order_refuses_the_build() {
    meta_rig::seal_global_tables();
    crucible::test::RigLog metalog{};
    meta_rig::with_idle_thread(metalog, crucible::PipelineLimits{},
                               [](crucible::test::RigLog& log, BackgroundThread const& /*bt*/, auto& stopped) noexcept {
                                   check_meta_out_of_order_refuses_the_build(log, stopped);
                               });

    ::fixy::check::pass(kTest, "  meta_out_of_order_refuses_the_build:       PASSED\n");
}

// A work whose op names records past the head of the log refuses the build.
// The build read such records with no check before, and a raw read past the
// head of an empty log gave a record.
template <class Stopped>
static void check_unpublished_meta_refuses_the_build(crucible::test::RigLog& metalog, Stopped& stopped) noexcept {
    using namespace meta_rig;
    const auto test = ::foundation::effects::testing::test();
    const crucible::MetaLogConsumerView log = metalog.view();
    crucible::FoldableNumericsHash const numerics = stopped.numerics();

    Work past_the_head;
    past_the_head.push_row(Work::output_entry(0), MetaIndex{metalog.total_produced().raw() + 4096},
                           crucible::OpDepth{});

    crucible::TraceScratch scratch{Bytes{size_t{1} << 16}};
    const auto build = [&past_the_head, log, numerics, &test, &scratch](BuildState& state) noexcept {
        scratch.arena.with_epoch<crucible::TraceGraphPlan>(
            [&past_the_head, &state, log, numerics, alloc = test.alloc](crucible::TraceScratch::Epoch& epoch,
                                                                        crucible::TraceGraphSlot graph_slot) noexcept {
                const BackgroundThread::TraceBuild refused =
                    past_the_head.build(state, log, numerics, alloc, epoch, std::move(graph_slot));
                CRUCIBLE_TEST_ASSERT(kTest, refused.err().expect("records past the head refuse the build")
                                                == BackgroundThread::BuildRefusal::MetaRunNotPublished);
            });
    };
    stopped.with_trace_build_state(build);
}

void test_unpublished_meta_refuses_the_build() {
    meta_rig::seal_global_tables();
    crucible::test::RigLog metalog{};
    meta_rig::with_idle_thread(metalog, crucible::PipelineLimits{},
                               [](crucible::test::RigLog& log, BackgroundThread const& /*bt*/, auto& stopped) noexcept {
                                   check_unpublished_meta_refuses_the_build(log, stopped);
                               });

    ::fixy::check::pass(kTest, "  unpublished_meta_refuses_the_build:        PASSED\n");
}

// The floors that a test reads after a build, and the word of the stage that gives the
// records back.
struct ToldFloors final {
    BackgroundThread::CopyNotice::Floors const floors{MetaIndex{0}, crucible::TailRecord{0}};
    ::fixy::concurrent::ParkWord const releaser{crucible::test::make_test_ring_seed()};

    // The notice of a work whose last record stands before the position.
    [[nodiscard]] BackgroundThread::CopyNotice notice_behind(MetaIndex position) const noexcept {
        return BackgroundThread::CopyNotice{::fixy::erase_brand(::fixy::to(floors)),
                                            ::fixy::erase_brand(::fixy::to(releaser)), position,
                                            crucible::TailRecord{0}};
    }
};

// The writer of the floors of a test with no pipeline.
struct TestCopier final {};

// The floor of the records follows the positions of a copy.  It stops at the floor behind the work,
// because a later work can hold the records from there on.  The floor of the tails waits for the end
// of the copy.
void test_a_notice_stops_at_the_floor_behind_the_work() {
    using Notice = crucible::CopyNotice<TestCopier, MetaIndex, crucible::TailRecord>;
    Notice::Floors const floors{MetaIndex{0}, crucible::TailRecord{0}};
    ::fixy::concurrent::ParkWord const releaser{crucible::test::make_test_ring_seed()};
    Notice const copied{::fixy::erase_brand(::fixy::to(floors)), ::fixy::erase_brand(::fixy::to(releaser)),
                        MetaIndex{10}, crucible::TailRecord{3}};
    copied.tell_copied(TestCopier{}, MetaIndex{4});
    CRUCIBLE_TEST_ASSERT(kTest, floors.records() == MetaIndex{4} && floors.tails() == crucible::TailRecord{0});
    copied.tell_copied(TestCopier{}, MetaIndex{12});
    CRUCIBLE_TEST_ASSERT(kTest, floors.records() == MetaIndex{10} && floors.tails() == crucible::TailRecord{0});
    copied.tell(TestCopier{});
    CRUCIBLE_TEST_ASSERT(kTest, floors.records() == MetaIndex{10} && floors.tails() == crucible::TailRecord{3});

    ::fixy::check::pass(kTest, "  a_notice_stops_at_the_floor_behind_the_work: PASSED\n");
}

// A raw entry with more scalars than the five slots of an entry skips the
// trust ladder.  Its op takes the slots that the entry holds, so the counts of
// the ops do not sum to the raw total of the scan, and the build refuses the
// region.  The build ended the process at the check of the count before.  The
// same work with five scalars builds, and its op holds the five.
//
// The refusal comes right after the copy of the records, where the rest of the build
// begins.  The floors stand behind the refused work, so the build told that it is through
// with the records before the refusal, and not at its end.
template <class Stopped>
static void check_scalars_past_the_slots_refuse_the_build(crucible::test::RigLog& metalog, Stopped& stopped) noexcept {
    using namespace meta_rig;
    const auto test = ::foundation::effects::testing::test();
    crucible::TraceScratch scratch{Bytes{size_t{1} << 16}};
    const crucible::MetaLogConsumerView log = metalog.view();
    crucible::FoldableNumericsHash const numerics = stopped.numerics();
    ToldFloors const told{};
    Work past_the_slots;
    (void)past_the_slots.push_op_with_meta(metalog, 0);
    const MetaIndex copied_end{past_the_slots.push_op_with_meta(metalog, 1)};
    TraceRing::Entry seven_scalars = Work::scalar_entry(2, 1, 2);
    seven_scalars.num_scalar_args = 7;
    past_the_slots.push_row(seven_scalars, MetaIndex::none(), crucible::OpDepth{});
    TraceRing::Entry five_scalars = Work::scalar_entry(0, 1, 2);
    five_scalars.num_scalar_args = 5;
    Work at_the_slots;
    at_the_slots.push_row(five_scalars, MetaIndex::none(), crucible::OpDepth{});

    ::fixy::Option<BuiltRegion> built{};
    const auto build = [&past_the_slots, &at_the_slots, log, numerics, &test, &scratch, &built,
                        copied = told.notice_behind(copied_end)](BuildState& state) noexcept {
        scratch.arena.with_epoch<TwoGraphs>([&past_the_slots, &at_the_slots, &state, log, numerics, alloc = test.alloc,
                                             &built, copied](crucible::TraceScratch::Epoch& epoch,
                                                             crucible::TraceGraphSlot refused_slot,
                                                             crucible::TraceGraphSlot built_slot) noexcept {
            const BackgroundThread::TraceBuild refused =
                past_the_slots.build(state, log, numerics, alloc, epoch, std::move(refused_slot), copied);
            CRUCIBLE_TEST_ASSERT(kTest, refused.err().expect("an entry with seven scalars refuses the build")
                                            == BackgroundThread::BuildRefusal::RunCountMismatch);
            built = ::fixy::Option<BuiltRegion>::some(
                BuiltRegion{at_the_slots.build(state, log, numerics, alloc, epoch, std::move(built_slot))
                                .expect("five scalars build")
                                .region});
        });
    };
    stopped.with_trace_build_state(build);
    CRUCIBLE_TEST_ASSERT(kTest, told.floors.records() == copied_end);
    BuiltRegion const region = std::move(built).expect("the epoch built the region");
    const crucible::TraceEntry& op = *region.ops().get(0).expect("the region holds its one op");
    CRUCIBLE_TEST_ASSERT(kTest, op.num_scalar_args() == 5 && op.scalar_args().size() == 5);
}

void test_scalars_past_the_slots_refuse_the_build() {
    meta_rig::seal_global_tables();
    crucible::test::RigLog metalog{};
    meta_rig::with_idle_thread(metalog, crucible::PipelineLimits{},
                               [](crucible::test::RigLog& log, BackgroundThread const& /*bt*/, auto& stopped) noexcept {
                                   check_scalars_past_the_slots_refuse_the_build(log, stopped);
                               });

    ::fixy::check::pass(kTest, "  scalars_past_the_slots_refuse_the_build:   PASSED\n");
}

// A trace of 130 ops, each with 64 inputs of their own storage, holds 8320
// storages.  The slots of a build stopped at 8192 before, and each storage
// past that kept the slot id of no slot while the region built.  Each
// storage now gets its slot.
template <class Stopped>
static void check_each_storage_gets_a_slot(crucible::test::RigLog& metalog, Stopped& stopped) noexcept {
    using namespace meta_rig;
    constexpr uint32_t kOps = 130;
    constexpr uint32_t kInputs = 64;
    constexpr uint32_t kStorages = kOps * kInputs;
    const auto test = ::foundation::effects::testing::test();
    const ::fixy::HeapArray<crucible::TensorMeta> records = ::fixy::mint_heap_array_with<crucible::TensorMeta>(
        test.alloc, ::fixy::HeapCount<crucible::TensorMeta>::constant<kStorages>(), [](std::size_t position) noexcept {
            return output_meta(::fixy::narrow<uint32_t>(position).expect("the storages fit 32 bits"));
        });
    const MetaIndex first = metalog.append_metas(records.view());
    CRUCIBLE_TEST_ASSERT(kTest, first.is_valid());
    const crucible::TraceOpColumns ops = ::fixy::mint_heap_columns(
        test.alloc, ::fixy::ElementCount{kOps},
        [](std::size_t position) noexcept {
            TraceRing::Entry entry =
                Work::output_entry(::fixy::narrow<uint32_t>(position).expect("the ops fit 32 bits"));
            entry.num_outputs = 0;
            entry.num_inputs = kInputs;
            return entry;
        },
        [first](std::size_t position) noexcept { return MetaIndex{first.raw() + position * kInputs}; },
        [](std::size_t /*position*/) noexcept { return crucible::ScopeHash{}; },
        [](std::size_t /*position*/) noexcept { return crucible::CallsiteHash{}; },
        [](std::size_t /*position*/) noexcept { return crucible::OpDepth{}; },
        [](std::size_t /*position*/) noexcept { return crucible::OpTail{}; });
    const crucible::MetaLogConsumerView log = metalog.view();
    crucible::FoldableNumericsHash const numerics = stopped.numerics();
    crucible::TraceScratch scratch{Bytes{size_t{1} << 20}};
    ::fixy::Option<BuiltRegion> built{};
    const auto build = [&ops, log, numerics, &test, &scratch, &built](BuildState& state) noexcept {
        scratch.arena.with_epoch<crucible::TraceGraphPlan>(
            [&ops, &state, log, numerics, alloc = test.alloc, &built](crucible::TraceScratch::Epoch& epoch,
                                                                      crucible::TraceGraphSlot graph_slot) noexcept {
                built = ::fixy::Option<BuiltRegion>::some(BuiltRegion{
                    BackgroundThread::build_trace_from(state, log, alloc, ::foundation::effects::testing::test().block,
                                                       epoch, std::move(graph_slot), ops.view(), {}, numerics)
                        .expect("the trace of the storages builds")
                        .region});
            });
    };
    stopped.with_trace_build_state(build);
    BuiltRegion const region = std::move(built).expect("the epoch built the region");
    CRUCIBLE_TEST_ASSERT(kTest, region.slots().size() == kStorages && "each storage of the trace gets a slot");
}

void test_each_storage_gets_a_slot() {
    meta_rig::seal_global_tables();
    crucible::test::RigLog metalog{};
    meta_rig::with_idle_thread(metalog, crucible::PipelineLimits{},
                               [](crucible::test::RigLog& log, BackgroundThread const& /*bt*/, auto& stopped) noexcept {
                                   check_each_storage_gets_a_slot(log, stopped);
                               });

    ::fixy::check::pass(kTest, "  each_storage_gets_a_slot:                  PASSED\n");
}

// Three raw entries that the trust ladder refuses: a word of the data slots
// that names slot 7, and an op with one input and an op with one output past the
// ports of a source.  The scan refuses each, so the fill writes no such port.
template <class Stopped>
static void check_raw_entries_past_the_ladder_refuse_the_build(crucible::test::RigLog& metalog,
                                                               Stopped& stopped) noexcept {
    using namespace meta_rig;
    const auto test = ::foundation::effects::testing::test();
    crucible::TraceScratch scratch{Bytes{size_t{1} << 16}};
    const crucible::MetaLogConsumerView log = metalog.view();
    crucible::FoldableNumericsHash const numerics = stopped.numerics();
    TraceRing::Entry data_past_the_slots = Work::scalar_entry(0, 1, 2);
    data_past_the_slots.data_slot_bits = 0x80;
    Work data_work;
    data_work.push_row(data_past_the_slots, MetaIndex::none(), crucible::OpDepth{});
    TraceRing::Entry many_inputs = Work::output_entry(1);
    many_inputs.num_outputs = 0;
    many_inputs.num_inputs = crucible::kMaxOpInputs + 1;
    Work inputs_work;
    inputs_work.push_row(many_inputs, MetaIndex{0}, crucible::OpDepth{});
    TraceRing::Entry many_outputs = Work::output_entry(2);
    many_outputs.num_outputs = crucible::kMaxOpOutputs + 1;
    Work outputs_work;
    outputs_work.push_row(many_outputs, MetaIndex{0}, crucible::OpDepth{});

    const auto build = [&data_work, &inputs_work, &outputs_work, log, numerics, &test,
                        &scratch](BuildState& state) noexcept {
        scratch.arena.with_epoch<ThreeGraphs>(
            [&data_work, &inputs_work, &outputs_work, &state, log, numerics,
             alloc = test.alloc](crucible::TraceScratch::Epoch& epoch, crucible::TraceGraphSlot data_slot,
                                 crucible::TraceGraphSlot inputs_slot, crucible::TraceGraphSlot outputs_slot) noexcept {
                const BackgroundThread::TraceBuild data_refused =
                    data_work.build(state, log, numerics, alloc, epoch, std::move(data_slot));
                CRUCIBLE_TEST_ASSERT(kTest, data_refused.err().expect("a data slot past the slots refuses the build")
                                                == BackgroundThread::BuildRefusal::EntryPastTheLadder);
                const BackgroundThread::TraceBuild inputs_refused =
                    inputs_work.build(state, log, numerics, alloc, epoch, std::move(inputs_slot));
                CRUCIBLE_TEST_ASSERT(kTest, inputs_refused.err().expect("one input past the ports refuses the build")
                                                == BackgroundThread::BuildRefusal::EntryPastTheLadder);
                const BackgroundThread::TraceBuild outputs_refused =
                    outputs_work.build(state, log, numerics, alloc, epoch, std::move(outputs_slot));
                CRUCIBLE_TEST_ASSERT(kTest, outputs_refused.err().expect("one output past the ports refuses the build")
                                                == BackgroundThread::BuildRefusal::EntryPastTheLadder);
            });
    };
    stopped.with_trace_build_state(build);
}

void test_raw_entries_past_the_ladder_refuse_the_build() {
    meta_rig::seal_global_tables();
    crucible::test::RigLog metalog{};
    meta_rig::with_idle_thread(metalog, crucible::PipelineLimits{},
                               [](crucible::test::RigLog& log, BackgroundThread const& /*bt*/, auto& stopped) noexcept {
                                   check_raw_entries_past_the_ladder_refuse_the_build(log, stopped);
                               });

    ::fixy::check::pass(kTest, "  raw_entries_past_the_ladder_refuse_the_build: PASSED\n");
}

// The order that the pipeline permits: the build stage builds a graph and
// then meets an overflow in the next work, before the publish stage publishes
// the graph.  The publish moves no tail.  Each release moves the tail to a
// floor past it, and a floor at or before the tail changes nothing.
template <class Stopped>
static void check_publish_stage_releases_in_order(crucible::test::RigLog& log, Stopped& stopped) noexcept {
    using namespace meta_rig;
    const auto test = ::foundation::effects::testing::test();

    Work first;
    (void)first.push_op_with_meta(log, 0);
    (void)first.push_op_with_meta(log, 1);
    const uint64_t first_end = first.push_op_with_meta(log, 2);

    Work overflowing;
    (void)overflowing.push_op_with_meta(log, 3);
    const uint64_t overflow_end = overflowing.push_op_with_meta(log, 4);
    overflowing.push_op_without_meta(5);

    // The job takes the region of the build, which moves to the thread of the
    // publish stage, and not the build, which borrows the graph of the epoch.
    // No pipeline runs, so each job runs on this thread, and the caller reads
    // the tail after each one.
    crucible::TraceScratch scratch{Bytes{size_t{1} << 16}};
    const crucible::MetaLogConsumerView read_log = log.view();
    crucible::FoldableNumericsHash const numerics = stopped.numerics();
    ::fixy::Option<BuiltRegion::Parts> first_built{};
    const auto build = [&first, &overflowing, read_log, numerics, &test, &scratch,
                        &first_built](BuildState& state) noexcept {
        scratch.arena.with_epoch<crucible::TraceGraphPlan>(
            [&first, &state, read_log, numerics, alloc = test.alloc,
             &first_built](crucible::TraceScratch::Epoch& epoch, crucible::TraceGraphSlot graph_slot) noexcept {
                BackgroundThread::TraceBuild built =
                    first.build(state, read_log, numerics, alloc, epoch, std::move(graph_slot));
                CRUCIBLE_TEST_ASSERT(kTest, built.is_ok());
                first_built =
                    ::fixy::Option<BuiltRegion::Parts>::some(std::move(built).expect("the first work builds").region);
            });
        scratch.arena.with_epoch<crucible::TraceGraphPlan>(
            [&overflowing, &state, read_log, numerics,
             alloc = test.alloc](crucible::TraceScratch::Epoch& epoch, crucible::TraceGraphSlot graph_slot) noexcept {
                const BackgroundThread::TraceBuild overflowed =
                    overflowing.build(state, read_log, numerics, alloc, epoch, std::move(graph_slot));
                CRUCIBLE_TEST_ASSERT(kTest, overflowed.is_err());
            });
    };
    stopped.with_trace_build_state(build);
    CRUCIBLE_TEST_ASSERT(kTest, log.total_released() == MetaIndex{0});

    crucible::PlannedRegion first_region =
        plan_parts(std::move(first_built).expect("the first epoch built the region"));
    stopped.run_on_publish_stage(
        [&](BackgroundThread::PublishStageView& owner, BackgroundThread::PublishStage const& stage) noexcept {
            test_background_thread_run_in_row::publish_planned(owner, stage, std::move(first_region));
        });
    CRUCIBLE_TEST_ASSERT(kTest, log.total_released() == MetaIndex{0} && "the publish of a region moved the tail");
    const auto release_to = [&stopped](MetaIndex meta_floor) {
        stopped.run_on_publish_stage([meta_floor](BackgroundThread::PublishStageView& owner,
                                                  BackgroundThread::PublishStage const& stage) noexcept {
            owner.release_meta_log(stage, meta_floor);
        });
    };
    release_to(MetaIndex{first_end});
    CRUCIBLE_TEST_ASSERT(kTest, log.total_released() == MetaIndex{first_end});
    release_to(MetaIndex{1});
    CRUCIBLE_TEST_ASSERT(kTest,
                         log.total_released() == MetaIndex{first_end} && "a floor before the tail moved the tail");
    release_to(MetaIndex{overflow_end});
    CRUCIBLE_TEST_ASSERT(kTest, log.total_released() == MetaIndex{overflow_end});
}

void test_publish_stage_releases_in_order() {
    meta_rig::seal_global_tables();
    crucible::test::RigLog metalog{};
    meta_rig::with_idle_thread(metalog, crucible::PipelineLimits{},
                               [](crucible::test::RigLog& log, BackgroundThread const& /*bt*/, auto& stopped) noexcept {
                                   check_publish_stage_releases_in_order(log, stopped);
                               });

    ::fixy::check::pass(kTest, "  publish_stage_releases_in_order:           PASSED\n");
}

// The release goes through the four stages of a running pipeline.  The last
// iteration that the detector cuts meets the overflow, and the work makes no
// region.  The floor of the last commit marker is the position of the K ops
// that the detect stage keeps, so the tail ends at the head: each record is
// free.
template <class Running>
static void check_pipeline_releases_after_overflow(crucible::test::TraceRig& rig, BackgroundThread const& bt,
                                                   Running running) noexcept {
    using namespace meta_rig;

    // The detector accepts the period of one iteration and then cuts each
    // iteration after it.  The last iteration below meets the overflow at
    // OVERFLOW_OP, after the ops before it put their metadata in the log.
    constexpr uint32_t OPS_PER_ITER = 8;
    constexpr uint32_t ITERS = 7;
    constexpr uint32_t OVERFLOW_OP = 4;
    auto push = [&](uint32_t op, MetaIndex index, uint16_t num_outputs) {
        TraceRing::Entry entry{};
        entry.schema_hash = crucible::SchemaHash{0x9000ULL + op};
        entry.shape_hash = crucible::ShapeHash{0xA000ULL + op};
        entry.num_outputs = num_outputs;
        while (!rig.has_room())
            CRUCIBLE_SPIN_PAUSE;
        CRUCIBLE_TEST_ASSERT(kTest, rig.append_entry(entry, index, crucible::ScopeHash{0}, crucible::CallsiteHash{0}));
    };

    uint64_t overflow_end = 0;
    for (uint32_t iter = 0; iter < ITERS; ++iter) {
        const bool is_last = iter + 1 == ITERS;
        for (uint32_t op = 0; op < OPS_PER_ITER; ++op) {
            if (is_last && op == OVERFLOW_OP) {
                push(op, MetaIndex::none(), 1);
                continue;
            }
            const ::fixy::FixedArray<crucible::TensorMeta, 1> record{output_meta(op)};
            const MetaIndex index = rig.append_metas(record.view());
            CRUCIBLE_TEST_ASSERT(kTest, index.is_valid());
            if (is_last && op + 1 == OVERFLOW_OP) overflow_end = index.raw() + 1;
            push(op, index, 1);
        }
    }
    // The detector cuts an iteration when the first K ops of the next one
    // arrive.  These ops carry no tensor.
    for (uint32_t op = 0; op < crucible::IterationDetector::K; ++op)
        push(op, MetaIndex::none(), 0);

    const uint64_t target = rig.ring_total_produced();
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(10);
    while (bt.total_processed.load_acquire() < target && std::chrono::steady_clock::now() < deadline) {
        CRUCIBLE_SPIN_PAUSE;
    }
    CRUCIBLE_TEST_ASSERT(kTest,
                         bt.total_processed.load_acquire() >= target && "the pipeline did not process every entry");
    static_cast<void>(std::move(running).stop());

    CRUCIBLE_TEST_ASSERT(kTest, overflow_end != 0u);
    CRUCIBLE_TEST_ASSERT(kTest, rig.log_total_released() == rig.log_total_produced()
                                    && "the floor of the last commit marker did not release each record");
}

void test_pipeline_releases_after_overflow() {
    crucible::test::TraceRig rig{};
    crucible::with_background_thread(
        ::foundation::effects::testing::test().alloc, rig.ring_side(), rig.log_side(), {},
        [&rig](BackgroundThread const& bt, auto stopped) noexcept {
            check_pipeline_releases_after_overflow(
                rig, bt, std::move(stopped).start(::fixy::InitLoadCtx{::foundation::effects::testing::init()}));
        });

    ::fixy::check::pass(kTest, "  pipeline_releases_after_overflow:          PASSED (tail={})\n",
                        static_cast<unsigned long long>(rig.log_total_released().raw()));
}

// The region of the last publish on a handle of a stop.  The job keeps the
// region, so the link names a region that the store keeps.
template <class Stopped>
[[nodiscard]] static crucible::ConstRegionLink keep_published_region(Stopped& stopped) noexcept {
    return stopped.run_on_publish_stage(
        [](BackgroundThread::PublishStageView& owner, BackgroundThread::PublishStage const& stage) noexcept {
            return owner.keep_active_region(stage);
        });
}

// The ops of the region of a built graph hold a copy of the run of the metadata
// log that the build read.  The floor of a later commit marker releases the
// run, and the foreground then writes new records over it.  The region lives as
// long as its memory, and no op points into the buffer of the log.
template <class Stopped>
static void check_built_graph_owns_its_metadata(crucible::test::RigLog& metalog, Stopped& stopped) noexcept {
    using namespace meta_rig;
    const auto test = ::foundation::effects::testing::test();

    constexpr uint32_t OPS = 4;
    Work work;
    for (uint32_t op = 0; op < OPS; ++op)
        (void)work.push_op_with_meta(metalog, op);

    crucible::TraceScratch scratch{Bytes{size_t{1} << 16}};
    const crucible::MetaLogConsumerView log = metalog.view();
    crucible::FoldableNumericsHash const numerics = stopped.numerics();
    ::fixy::Option<BuiltRegion::Parts> built_parts{};
    const auto build = [&work, log, numerics, &test, &scratch, &built_parts](BuildState& state) noexcept {
        scratch.arena.with_epoch<crucible::TraceGraphPlan>([&work, &state, log, numerics, alloc = test.alloc,
                                                            &built_parts](
                                                               crucible::TraceScratch::Epoch& epoch,
                                                               crucible::TraceGraphSlot graph_slot) noexcept {
            auto [graph, region_parts] =
                work.build(state, log, numerics, alloc, epoch, std::move(graph_slot)).expect("the work builds a graph");

            for (uint32_t op = 0; op < OPS; ++op) {
                // The expect ends the process when the op holds no output metadata.
                const crucible::TensorMeta& first_meta =
                    *graph->op(region_parts.ops(), crucible::OpIndex{op})
                         .output_metas()
                         .get(0)
                         .expect("a test reads an element at or past the count of its View");
                CRUCIBLE_TEST_ASSERT(kTest, !log->holds_record(first_meta)
                                                && "an op of the graph points into the buffer of the metadata log");
                CRUCIBLE_TEST_ASSERT(kTest, first_meta.data_ptr == output_meta(op).data_ptr);
                CRUCIBLE_TEST_ASSERT(kTest, crucible::raw_tensor_dim(first_meta.sizes[0]) == 64);
            }
            // The graph gives the entry of the ops that the caller gives, and no
            // copy of it.
            CRUCIBLE_TEST_ASSERT(kTest,
                                 ::fixy::address_of(::fixy::to(graph->op(region_parts.ops(), crucible::OpIndex{0})))
                                     == ::fixy::address_of(region_parts.ops().get(0).expect("the region holds op 0")));
            built_parts = ::fixy::Option<BuiltRegion::Parts>::some(std::move(region_parts));
        });
    };
    stopped.with_trace_build_state(build);
    BuiltRegion::Parts parts = std::move(built_parts).expect("the epoch built the region");
    ::fixy::Address const first_op_address =
        ::fixy::address_of(parts.ops().get(0).expect("the region of the build holds op 0"));
    crucible::PlannedRegion planned = plan_parts(std::move(parts));

    // The region of the publish holds the same ops, and a release to the end
    // of the run moves the tail past it.
    stopped.run_on_publish_stage(
        [&](BackgroundThread::PublishStageView& owner, BackgroundThread::PublishStage const& stage) noexcept {
            test_background_thread_run_in_row::publish_planned(owner, stage, std::move(planned));
            owner.release_meta_log(stage, MetaIndex{OPS});
        });
    const crucible::ConstRegionLink published = keep_published_region(stopped);
    const crucible::DagRef<const crucible::RegionNode> region =
        crucible::ConstRegionLink{published}.expect("the publish gives the active region");
    CRUCIBLE_TEST_ASSERT(kTest, ::fixy::address_of(::fixy::to(region->op_at(0))) == first_op_address);
    CRUCIBLE_TEST_ASSERT(kTest, metalog.total_released() == MetaIndex{OPS});
}

void test_built_graph_owns_its_metadata() {
    meta_rig::seal_global_tables();
    crucible::test::RigLog metalog{};
    meta_rig::with_idle_thread(metalog, crucible::PipelineLimits{},
                               [](crucible::test::RigLog& log, BackgroundThread const& /*bt*/, auto& stopped) noexcept {
                                   check_built_graph_owns_its_metadata(log, stopped);
                               });

    ::fixy::check::pass(kTest, "  built_graph_owns_its_metadata:             PASSED\n");
}

// The log starts two records before the wrap of 32 bits.
static constexpr uint32_t BELOW_WRAP = 0xFFFFFFFEu;

// The two counters of the metadata log count each record that the log held.
// A run of ops whose metadata passes 2^32 records builds, the region holds the
// metadata of each op, and the release moves the tail past 2^32.
template <class Stopped>
static void check_build_and_release_pass_two_to_the_32(crucible::test::RigLog& metalog, Stopped& stopped) noexcept {
    using namespace meta_rig;
    const auto test = ::foundation::effects::testing::test();

    constexpr uint32_t OPS = 4;
    Work work;
    uint64_t run_end = 0;
    for (uint32_t op = 0; op < OPS; ++op)
        run_end = work.push_op_with_meta(metalog, op);
    CRUCIBLE_TEST_ASSERT(kTest, run_end == uint64_t{BELOW_WRAP} + OPS);

    crucible::TraceScratch scratch{Bytes{size_t{1} << 16}};
    const crucible::MetaLogConsumerView log = metalog.view();
    crucible::FoldableNumericsHash const numerics = stopped.numerics();
    ::fixy::Option<BuiltRegion::Parts> built_parts{};
    const auto build = [&work, log, numerics, &test, &scratch, &built_parts](BuildState& state) noexcept {
        scratch.arena.with_epoch<crucible::TraceGraphPlan>([&work, &state, log, numerics, alloc = test.alloc,
                                                            &built_parts](
                                                               crucible::TraceScratch::Epoch& epoch,
                                                               crucible::TraceGraphSlot graph_slot) noexcept {
            auto [graph, region_parts] =
                work.build(state, log, numerics, alloc, epoch, std::move(graph_slot)).expect("the work builds a graph");
            for (uint32_t op = 0; op < OPS; ++op) {
                const crucible::TensorMeta& first_meta =
                    *graph->op(region_parts.ops(), crucible::OpIndex{op})
                         .output_metas()
                         .get(0)
                         .expect("a test reads an element at or past the count of its View");
                CRUCIBLE_TEST_ASSERT(kTest, first_meta.data_ptr == output_meta(op).data_ptr);
            }
            built_parts = ::fixy::Option<BuiltRegion::Parts>::some(std::move(region_parts));
        });
    };
    stopped.with_trace_build_state(build);
    crucible::PlannedRegion planned = plan_parts(std::move(built_parts).expect("the epoch built the region"));

    stopped.run_on_publish_stage(
        [&](BackgroundThread::PublishStageView& owner, BackgroundThread::PublishStage const& stage) noexcept {
            test_background_thread_run_in_row::publish_planned(owner, stage, std::move(planned));
            owner.release_meta_log(stage, MetaIndex{run_end});
        });
    CRUCIBLE_TEST_ASSERT(kTest, metalog.total_released() == MetaIndex{run_end}
                                    && "the release did not move the tail past 2^32");
}

void test_build_and_release_pass_two_to_the_32() {
    meta_rig::seal_global_tables();
    crucible::test::RigLog metalog{MetaIndex{BELOW_WRAP}};
    meta_rig::with_idle_thread(metalog, crucible::PipelineLimits{},
                               [](crucible::test::RigLog& log, BackgroundThread const& /*bt*/, auto& stopped) noexcept {
                                   check_build_and_release_pass_two_to_the_32(log, stopped);
                               });

    ::fixy::check::pass(kTest, "  build_and_release_pass_two_to_the_32:      PASSED\n");
}

// An op with no tensors has no metadata index.  Its scalar arguments still go
// into its entry, so they fold into the content hash.  Two such ops that
// differ only in a scalar then give two content hashes.  Before, the entry
// kept the count and no scalar, and the two hashes were one.
template <class Stopped>
static void check_scalars_of_an_op_with_no_tensors(crucible::test::RigLog& metalog, Stopped& stopped) noexcept {
    using namespace meta_rig;
    // The ops have no metadata index, so the build reads no record of the log.
    const auto test = ::foundation::effects::testing::test();
    crucible::TraceScratch scratch{Bytes{size_t{1} << 16}};
    const crucible::MetaLogConsumerView log = metalog.view();
    crucible::FoldableNumericsHash const numerics = stopped.numerics();

    Work five_six;
    five_six.push_op_with_scalars(0, 5, 6);
    Work five_seven;
    five_seven.push_op_with_scalars(0, 5, 7);
    ::fixy::Option<BuiltRegion> built_a{};
    ::fixy::Option<BuiltRegion> built_b{};
    const auto build = [&five_six, &five_seven, log, numerics, &test, &scratch, &built_a,
                        &built_b](BuildState& state) noexcept {
        scratch.arena.with_epoch<TwoGraphs>([&five_six, &five_seven, &state, log, numerics, alloc = test.alloc,
                                             &built_a, &built_b](crucible::TraceScratch::Epoch& epoch,
                                                                 crucible::TraceGraphSlot six_slot,
                                                                 crucible::TraceGraphSlot seven_slot) noexcept {
            built_a = ::fixy::Option<BuiltRegion>::some(
                BuiltRegion{five_six.build(state, log, numerics, alloc, epoch, std::move(six_slot))
                                .expect("the work builds a graph")
                                .region});
            built_b = ::fixy::Option<BuiltRegion>::some(
                BuiltRegion{five_seven.build(state, log, numerics, alloc, epoch, std::move(seven_slot))
                                .expect("the work builds a graph")
                                .region});
        });
    };
    stopped.with_trace_build_state(build);
    BuiltRegion const region_a = std::move(built_a).expect("the epoch built the first region");
    BuiltRegion const region_b = std::move(built_b).expect("the epoch built the second region");

    const crucible::TraceEntry& op = *region_a.ops().get(0).expect("the region holds its one op");
    CRUCIBLE_TEST_ASSERT(kTest, op.num_inputs() == 0 && op.num_outputs() == 0);
    CRUCIBLE_TEST_ASSERT(kTest, op.num_scalar_args() == 2 && op.scalar_args().size() == 2);
    CRUCIBLE_TEST_ASSERT(
        kTest, *op.scalar_args().get(0).expect("a test reads an element at or past the count of its View") == 5);
    CRUCIBLE_TEST_ASSERT(
        kTest, *op.scalar_args().get(1).expect("a test reads an element at or past the count of its View") == 6);
    CRUCIBLE_TEST_ASSERT(kTest, region_a.content_hash() != region_b.content_hash()
                                    && "two ops that differ only in a scalar must give two content hashes");
}

void test_scalars_of_an_op_with_no_tensors() {
    meta_rig::seal_global_tables();
    crucible::test::RigLog metalog{};
    meta_rig::with_idle_thread(metalog, crucible::PipelineLimits{},
                               [](crucible::test::RigLog& log, BackgroundThread const& /*bt*/, auto& stopped) noexcept {
                                   check_scalars_of_an_op_with_no_tensors(log, stopped);
                               });

    ::fixy::check::pass(kTest, "  scalars_of_an_op_with_no_tensors:          PASSED\n");
}

// The publish of a region builds its RegionNode in the arena of the region,
// and its MemoryPlan there too when the region has slots.  The build sizes
// the first block of that arena for the runs, the node and the plan, so the
// publish takes no block: the bytes of the arena after the publish are its
// bytes after the build.  A second block holds at least twice the bytes of
// the first, so a publish that takes one at least triples the bytes.
//
// Each output of the first work has a data pointer of its own, so each one is
// a slot of its own, and the run of the slots holds no spare slot.  The
// second work has no tensor, thus no slot, and its region has a node and no
// plan.
void test_publish_adds_no_block_to_the_region_arena() {
    using namespace meta_rig;
    seal_global_tables();

    crucible::test::RigLog metalog{};
    constexpr uint32_t OPS = 4;
    Work slotted;
    for (uint32_t op = 0; op < OPS; ++op)
        (void)slotted.push_op_with_meta(metalog, op);
    Work unslotted;
    unslotted.push_op_with_scalars(0, 5, 6);

    const PublishedBytes with_plan = publish_one_region(slotted, metalog);
    const PublishedBytes with_no_plan = publish_one_region(unslotted, metalog);
    CRUCIBLE_TEST_ASSERT(kTest, with_plan.built > Bytes{size_t{0}} && with_no_plan.built > Bytes{size_t{0}});
    CRUCIBLE_TEST_ASSERT(kTest,
                         with_plan.stored == with_plan.built && "the publish of a region with slots took a block");
    CRUCIBLE_TEST_ASSERT(kTest, with_no_plan.stored == with_no_plan.built
                                    && "the publish of a region with no slot took a block");

    ::fixy::check::pass(kTest, "  publish_adds_no_block_to_the_region_arena: PASSED\n");
}

// Publishes a region of two ops on the handle of a stop, and checks each field
// of its plan.  The first op reads a tensor that no op of the region makes.  The
// second op makes its output on a device.
template <class Stopped>
static void check_published_plan(crucible::test::RigLog& metalog, Stopped& stopped) noexcept {
    using namespace meta_rig;
    constexpr int8_t DEVICE_INDEX = 1;
    Work work;
    {
        const ::fixy::FixedArray<crucible::TensorMeta, 2> records{output_meta(7), output_meta(0)};
        const MetaIndex index = metalog.append_metas(records.view());
        TraceRing::Entry entry = Work::output_entry(0);
        entry.num_inputs = 1;
        work.push_row(entry, index, crucible::OpDepth{});
    }
    {
        crucible::TensorMeta on_device = output_meta(1);
        on_device.device_type = crucible::DeviceType::CUDA;
        on_device.device_idx = DEVICE_INDEX;
        const ::fixy::FixedArray<crucible::TensorMeta, 1> records{on_device};
        work.push_row(Work::output_entry(1), metalog.append_metas(records.view()), crucible::OpDepth{});
    }
    crucible::PlannedRegion planned = plan_parts(work.build_region(stopped, metalog.view()));
    stopped.run_on_publish_stage(
        [&planned](BackgroundThread::PublishStageView& owner, BackgroundThread::PublishStage const& stage) noexcept {
            test_background_thread_run_in_row::publish_planned(owner, stage, std::move(planned));
        });
    const crucible::ConstRegionLink published = keep_published_region(stopped);
    const crucible::DagRef<const crucible::RegionNode> region =
        crucible::ConstRegionLink{published}.expect("the publish gives the active region");
    const crucible::PlanLink link = region->plan.option();
    crucible::MemoryPlan const& plan = *crucible::PlanLink{link}.expect("the packing took the slots of the region");

    CRUCIBLE_TEST_ASSERT(kTest, plan.num_slots() == 3 && plan.num_external == 1);
    CRUCIBLE_TEST_ASSERT(kTest, plan.device_type == crucible::DeviceType::CUDA && plan.device_idx == DEVICE_INDEX);
    BackgroundThread::PlanTarget const target = stopped.plan_target();
    CRUCIBLE_TEST_ASSERT(kTest, plan.rank == target.rank && plan.world_size == target.world_size
                                    && plan.device_capability == target.device_capability.value());
    uint64_t highest_end = 0;
    for (crucible::TensorSlot const& slot : plan.slots.view()) {
        if (!slot.is_external) highest_end = ::fixy::max(highest_end, slot.offset_bytes + slot.nbytes);
    }
    CRUCIBLE_TEST_ASSERT(kTest, highest_end > 0 && plan.pool_bytes == highest_end
                                    && "the pool of the plan is not the one of its slots");
}

// The publish writes the figures of the packing into the plan, and the target
// of the last start.  Each part of the target has a value of its own, so a
// swap of two parts fails the test.
void test_publish_writes_each_field_of_a_plan() {
    meta_rig::seal_global_tables();
    crucible::test::RigLog metalog{};
    meta_rig::with_idle_thread(metalog, crucible::PipelineLimits{},
                               [](crucible::test::RigLog& log, BackgroundThread const& /*bt*/, auto& stopped) noexcept {
                                   auto running = std::move(stopped).start(
                                       ::fixy::InitLoadCtx{::foundation::effects::testing::init()},
                                       BackgroundThread::PlanTarget{.rank = 3, .world_size = 5});
                                   auto stopped_again = std::move(running).stop();
                                   CRUCIBLE_TEST_ASSERT(kTest, stopped_again.plan_target().rank == 3);
                                   check_published_plan(log, stopped_again);
                               });

    ::fixy::check::pass(kTest, "  publish_writes_each_field_of_a_plan:       PASSED\n");
}

// The bytes of the regions of the store, which a job reads through either handle.
template <class Handle>
static Bytes stored_region_bytes(Handle& handle) noexcept {
    Bytes bytes{size_t{0}};
    handle.run_on_publish_stage(
        [&bytes](BackgroundThread::PublishStageView& owner, BackgroundThread::PublishStage const& stage) noexcept {
            bytes = owner.region_bytes(stage);
        });
    return bytes;
}

// The iterations of the test below, and the count of regions that its queue keeps.
static constexpr uint32_t kIterationsBesideAPublish = 32;

// While the pipeline runs, a job runs on the publish stage, between two turns of
// the stage.  The publish stage writes the region store at each publish, and the
// thread of the Running handle reads the bytes of the regions of the store in a
// job.  The mailbox of the jobs orders the two, so the thread sanitizer reports
// no race.  The uncompiled queue keeps each region of the run, so the bytes only
// grow.  The bytes of the build scratch have no door of a Running handle.  The
// Stopped handle of the stop reads them.
template <class Running>
static void check_region_bytes_beside_a_publish(crucible::test::TraceRig& rig, BackgroundThread const& bt,
                                                Running running) noexcept {
    using namespace meta_rig;
    constexpr uint32_t OPS_PER_ITER = 8;
    CRUCIBLE_TEST_ASSERT(kTest, bt.uncompiled_regions().capacity() == kIterationsBesideAPublish);
    Bytes last = stored_region_bytes(running);
    for (uint32_t iter = 0; iter < kIterationsBesideAPublish; ++iter) {
        for (uint32_t op = 0; op < OPS_PER_ITER; ++op) {
            // The storage of each iteration has another size, so each iteration gets a region.
            crucible::TensorMeta output = output_meta(op);
            output.storage_nbytes = iter + 1;
            const ::fixy::FixedArray<crucible::TensorMeta, 1> record{output};
            const MetaIndex index = rig.append_metas(record.view());
            CRUCIBLE_TEST_ASSERT(kTest, index.is_valid());
            TraceRing::Entry entry{};
            entry.schema_hash = crucible::SchemaHash{0x9000ULL + op};
            entry.shape_hash = crucible::ShapeHash{0xA000ULL + op};
            entry.num_outputs = 1;
            while (!rig.has_room())
                CRUCIBLE_SPIN_PAUSE;
            CRUCIBLE_TEST_ASSERT(kTest,
                                 rig.append_entry(entry, index, crucible::ScopeHash{0}, crucible::CallsiteHash{0}));
        }
        const Bytes bytes = stored_region_bytes(running);
        CRUCIBLE_TEST_ASSERT(kTest, bytes >= last && "the store released a region of the queue");
        last = bytes;
    }
    const uint64_t target = rig.ring_total_produced();
    while (bt.total_processed.load_acquire() < target) {
        CRUCIBLE_SPIN_PAUSE;
    }
    CRUCIBLE_TEST_ASSERT(kTest, bt.uncompiled_regions().total() > 0u && "the pipeline published no region");
    auto stopped = std::move(running).stop();
    CRUCIBLE_TEST_ASSERT(kTest, stored_region_bytes(stopped) > Bytes{size_t{0}} && "the store holds no region");
    CRUCIBLE_TEST_ASSERT(kTest,
                         stopped.build_scratch_retained_bytes() > Bytes{size_t{0}} && "no build used the scratch");
}

void test_region_bytes_beside_a_publish() {
    crucible::test::TraceRig rig{};
    crucible::PipelineLimits limits{};
    limits.uncompiled_queue = ::fixy::Quantity<::fixy::unit::Element, uint32_t>{kIterationsBesideAPublish};
    crucible::with_background_thread(
        ::foundation::effects::testing::test().alloc, rig.ring_side(), rig.log_side(), {.limits = limits},
        [&rig](BackgroundThread const& bt, auto stopped) noexcept {
            check_region_bytes_beside_a_publish(
                rig, bt, std::move(stopped).start(::fixy::InitLoadCtx{::foundation::effects::testing::init()}));
        });

    ::fixy::check::pass(kTest, "  region_bytes_beside_a_publish:             PASSED\n");
}

// With no foreground, the store keeps the regions of the uncompiled queue and
// the last published region, and no other region.  A region that left the
// queue leaves the store at the sweep of that publish.  Each publish runs in a
// job, so the test counts the store after each one.  It also reads the content
// hash of each region of the queue, so a region that the sweep released too
// early is a use after free under the address sanitizer.
template <class Stopped>
static void check_store_releases_what_left_the_queue(crucible::test::RigLog& metalog, BackgroundThread const& bt,
                                                     Stopped& stopped) noexcept {
    using namespace meta_rig;
    const uint32_t capacity = bt.uncompiled_regions().capacity();
    constexpr uint32_t PUBLISHES = 20;
    ::fixy::FixedArray<crucible::ContentHash, PUBLISHES> hashes{};
    // The key of the first region, from the queue that holds it.  A queue of
    // no entry gives no key.
    ::fixy::Option<BackgroundThread::RegionKey> first_key{};
    for (const ::fixy::Index<PUBLISHES> publish : hashes.indices()) {
        Work work;
        work.push_op_with_scalars(0, static_cast<int64_t>(publish.raw()), 7);
        BuiltRegion::Parts region = work.build_region(stopped, metalog.view());
        hashes.set(publish, region.content_hash);
        crucible::PlannedRegion planned = plan_parts(std::move(region));
        const auto publish_and_check = [&](BackgroundThread::PublishStageView& owner,
                                           BackgroundThread::PublishStage const& stage) noexcept {
            test_background_thread_run_in_row::publish_planned(owner, stage, std::move(planned));
            const uint32_t published = static_cast<uint32_t>(publish.raw()) + 1u;
            const uint32_t queued = ::fixy::min(published, capacity);
            if (publish.raw() == 0 && capacity != 0) first_key = ::fixy::some(owner.uncompiled_regions().at(stage, 0));
            // The store keeps the first region while the queue holds it.  The
            // sweep of the publish that takes it out releases it, and its key
            // then gives no value, also after its slot holds a later region.
            // The match reads a copy of the key, because the arm reaches the
            // owner, and the owner holds sums of the type of the key.
            ::fixy::Option<BackgroundThread::RegionKey>{first_key}.match(
                [&owner, &stage, published, capacity](BackgroundThread::RegionKey key) noexcept {
                    const bool is_kept = published <= capacity;
                    CRUCIBLE_TEST_ASSERT(kTest, owner.holds_region(stage, key) == is_kept);
                    CRUCIBLE_TEST_ASSERT(kTest, owner.left_generation_of(stage, key).is_some() == is_kept);
                },
                [] noexcept {});
            CRUCIBLE_TEST_ASSERT(kTest, owner.region_count(stage) == ::fixy::max(queued, 1u)
                                            && "the store keeps the queue and the last region only");
            CRUCIBLE_TEST_ASSERT(kTest, owner.uncompiled_regions().size() == queued);
            for (uint32_t age = 0; age < queued; ++age) {
                const ::fixy::Index<PUBLISHES> pushed = ::fixy::Index<PUBLISHES>::check(publish.raw() - age)
                                                            .expect("the queue holds at most the published regions");
                const crucible::ContentHash content_hash =
                    owner
                        .with_region(stage, owner.uncompiled_regions().at(stage, age),
                                     [](crucible::RegionNode const& node) noexcept { return node.content_hash; })
                        .expect("the store keeps each region of the queue");
                CRUCIBLE_TEST_ASSERT(kTest, content_hash == hashes.at(pushed));
            }
            CRUCIBLE_TEST_ASSERT(kTest, owner.regions_dropped_full(stage) == 0u);
        };
        stopped.run_on_publish_stage(publish_and_check);
    }
}

void test_store_releases_what_left_the_queue() {
    using Count = ::fixy::Quantity<::fixy::unit::Element, uint32_t>;
    meta_rig::seal_global_tables();
    const ::fixy::FixedArray<uint32_t, 3> capacities{0u, 1u, 3u};
    for (const uint32_t capacity : capacities) {
        crucible::test::RigLog metalog{};
        crucible::PipelineLimits limits{};
        limits.region_store = Count{8};
        limits.uncompiled_queue = Count{capacity};
        meta_rig::with_idle_thread(metalog, limits,
                                   [](crucible::test::RigLog& log, BackgroundThread const& bt, auto& stopped) noexcept {
                                       check_store_releases_what_left_the_queue(log, bt, stopped);
                                   });
    }

    ::fixy::check::pass(kTest, "  store_releases_what_left_the_queue:        PASSED\n");
}

}  // namespace test_background_thread_run_in_row
