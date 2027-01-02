// The background drain loop exhibits four effect atoms: the background
// context tag itself, arena allocation while building a region, output
// through the region-ready callback, and a wait on the arena gate.  A caller
// therefore hands in a context whose row admits those four.
//
// The context is the evidence.  The pipeline thread takes it from the door
// of the background context, and a test takes it from the test witness.
// This file holds the accepting side.  The rejecting side needs a compile to
// fail, so it lives with the negative fixtures.
//
// The test is several source files that compile as three units, because one
// unit of them all compiles for too long.  This file includes the files of the
// drain loop and of the publish stage by name.  The files of the metadata log
// and of the sweep are units of their own.  Each file also parses alone
// (crucible_test of test/CMakeLists.txt):
//
//   background_thread_run_in_row.h      the shared part
//   this file                           the checks of the row, the bounded
//                                       queue and main
//   ..._drain.cpp                       the drain loop behind run_in_row
//   ..._publish.cpp                     the divergence reset and the
//                                       publish stage
//   ..._meta.cpp                        the release of the metadata log, and
//                                       the copy of its records
//   ..._sweep.cpp                       the sweep of the region store with a
//                                       foreground

#include "background_thread_run_in_row.h"
#include "trace_rig.h"

#include <crucible/BackgroundThread.h>
#include <crucible/Cipher.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Effect.h>
#include <foundation/effects/Row.h>

#include <bit>
#include <cstdint>
#include <cstdio>
#include <type_traits>
#include <utility>

using crucible::BackgroundThread;
namespace eff = ::foundation::effects;

namespace test_background_thread_run_in_row {

namespace {

// A region node with each field at its default, in the arena, which one frame
// on the arena builds.  A queue of the publish stage takes it as a stand-in
// for a published region.
[[nodiscard]] crucible::DagRef<crucible::RegionNode> mint_region_node(eff::Alloc alloc,
                                                                      ::fixy::BumpArena<crucible::DagArena>& arena) {
    return ::foundation::core::with_arena_frame(arena, [alloc](auto& frame) noexcept {
        return crucible::mint_dag_node<crucible::RegionNode>(alloc, frame).weaken();
    });
}

void test_t01_required_row_pinned() {
    static_assert(std::is_same_v<BackgroundThread::run_required_row,
                                 eff::Row<eff::Effect::Bg, eff::Effect::Alloc, eff::Effect::IO, eff::Effect::Block,
                                          eff::Effect::Nondet, eff::Effect::Div>>,
                  "BackgroundThread::run_required_row is exactly Row<Bg, Alloc, IO, Block, Nondet, Div>.");

    static_assert(eff::row_contains(^^BackgroundThread::run_required_row, eff::Effect::Bg));
    static_assert(eff::row_contains(^^BackgroundThread::run_required_row, eff::Effect::Alloc));
    static_assert(eff::row_contains(^^BackgroundThread::run_required_row, eff::Effect::IO));
    static_assert(eff::row_contains(^^BackgroundThread::run_required_row, eff::Effect::Block));
    // The pipeline waits to a deadline and commits with a time stamp, so it
    // reads a clock.
    static_assert(eff::row_contains(^^BackgroundThread::run_required_row, eff::Effect::Nondet));

    // Init and Test tag other entry points.  The drain loop exhibits neither.
    static_assert(!eff::row_contains(^^BackgroundThread::run_required_row, eff::Effect::Init));
    static_assert(!eff::row_contains(^^BackgroundThread::run_required_row, eff::Effect::Test));

    // The drain loop runs until the stop, with no bound.
    static_assert(eff::row_contains(^^BackgroundThread::run_required_row, eff::Effect::Div));

    static_assert(eff::row_size(^^BackgroundThread::run_required_row) == 6);

    ::fixy::check::pass(kTest, "  T01 required_row_pinned:                   PASSED\n");
}

// The one context that admits the row, and the contexts that do not.  These
// check the predicate.  Rejecting an actual call needs a substitution
// failure, which only a fixture that fails to compile can show.
void test_t02_context_matrix() {
    using Required = BackgroundThread::run_required_row;

    static_assert(eff::CtxAdmits<::fixy::BgLoadCtx, Required>);

    // Each background row below lacks one required atom or more.
    static_assert(!eff::CtxAdmits<::fixy::BgDrainCtx, Required>);  // lacks IO and Block
    static_assert(!eff::CtxAdmits<::fixy::BgCompileCtx, Required>);  // lacks Block
    static_assert(!eff::CtxAdmits<eff::Ctx<eff::Bg, eff::Row<eff::Effect::Alloc, eff::Effect::IO, eff::Effect::Block>>,
                                  Required>);  // lacks Bg
    static_assert(!eff::CtxAdmits<eff::Ctx<eff::Bg, eff::Row<eff::Effect::Bg, eff::Effect::IO, eff::Effect::Block>>,
                                  Required>);  // lacks Alloc

    // A start-up, a test and a foreground context each lack Bg.
    static_assert(!eff::CtxAdmits<::fixy::InitLoadCtx, Required>);
    static_assert(!eff::CtxAdmits<::fixy::TestRunnerCtx, Required>);
    static_assert(!eff::CtxAdmits<::fixy::HotFgCtx, Required>);

    // A value that is not a context admits nothing.
    static_assert(!eff::CtxAdmits<int, Required>);

    ::fixy::check::pass(kTest, "  T02 context_matrix:                        PASSED\n");
}

// The brand of a Stopped handle that no frame gives.
struct ProbeScope final {};

// The call expression sits inside decltype, where it is unevaluated, and only
// its type is taken.
void test_t03_api_surface_pinned() {
    using Stopped = BackgroundThread::Stopped<ProbeScope>;
    using ReturnT = decltype(std::declval<Stopped&>().run_in_row(std::declval<::crucible::PipelineCtx const&>()));
    static_assert(std::is_same_v<ReturnT, void>, "run_in_row(ctx) returns void.");
    static_assert(noexcept(std::declval<Stopped&>().run_in_row(std::declval<::crucible::PipelineCtx const&>())),
                  "run_in_row(ctx) is noexcept, because a thread body runs it.");

    ::fixy::check::pass(kTest, "  T03 api_surface_pinned:                    PASSED\n");
}

// The drain loop calls record_event while committing a region, so by
// transitivity its row has to contain record_event's row.  Narrowing the
// drain row would otherwise leave that downstream call unsatisfiable, and
// this inclusion fires before any caller reaches the violation itself.
void test_cross_fence_consistency() {
    using BgRow = BackgroundThread::run_required_row;
    using RecordRow = ::crucible::Cipher::record_event_required_row;

    static_assert(eff::Subrow<RecordRow, BgRow>, "BackgroundThread::run_required_row contains "
                                                 "Cipher::record_event_required_row. The background drain calls "
                                                 "record_event while committing a region, so a drain row that does "
                                                 "not admit IO and Block leaves that call site unsatisfiable.");

    // Containment runs one way only.  The drain row additionally admits Bg,
    // Alloc, Nondet and Div, so the two rows are not equal.
    static_assert(!eff::Subrow<BgRow, RecordRow>, "The background drain row strictly contains the record_event row: "
                                                  "Bg, Alloc, Nondet and Div are extra.");
    static_assert(eff::row_size(^^BgRow) == 6u);
    static_assert(eff::row_size(^^RecordRow) == 2u);

    ::fixy::check::pass(kTest, "  cross_fence_consistency:                   PASSED\n");
}

// Runs the job on the publish stage of a thread that runs no pipeline, so the
// job runs on this thread with the proof.
template <class Job>
void run_publish_job(Job job) {
    crucible::test::TraceRig rig{};
    crucible::with_background_thread(
        eff::testing::test().alloc, rig.ring_side(), rig.log_side(), {},
        [&job](BackgroundThread const& /*bt*/, auto stopped) noexcept { stopped.run_on_publish_stage(job); });
}

// The domain of the keys of the queue tests.  The queue only gives a key back,
// so a test takes its keys from a SlotMap of its own, whose values are the
// numbers of the pushes.
struct QueueKeys final {};

// A queue of the keys of a map of the test.
template <class Key>
using KeyQueue = crucible::UncompiledRegionQueue<BackgroundThread::PublishStage, Key>;

// The retained-region queue is bounded, so a process that publishes forever
// holds a constant number of pointers rather than one per region.  Driving
// past the bound directly is the only way to see the wrap.  A read of a slot
// takes the publish-stage proof.
void test_uncompiled_queue_is_bounded() {
    run_publish_job([](BackgroundThread::PublishStageView&, BackgroundThread::PublishStage const& stage) noexcept {
        constexpr uint32_t CAP = crucible::PipelineLimits::DEFAULT_UNCOMPILED_QUEUE;
        const auto alloc = ::foundation::effects::testing::test().alloc;
        // The queue keeps the address of each node that it takes, so the nodes
        // come from an arena that outlives the queue.
        ::fixy::BumpArena<crucible::DagArena> arena = ::fixy::mint_bump_arena<crucible::DagArena>(
            ::fixy::Quantity<::fixy::unit::Byte, std::size_t>{std::size_t{1} << 16});
        constexpr uint32_t OVERRUN = 4u * CAP + 3u;
        auto numbers = ::fixy::mint_slot_map<uint32_t, QueueKeys>(
            alloc, ::fixy::Quantity<::fixy::unit::Element, uint32_t>{OVERRUN});
        using Key = decltype(numbers)::key_type;
        ::fixy::TakeNote note{};
        KeyQueue<Key> queue{alloc, ::fixy::Quantity<::fixy::unit::Element, uint32_t>{CAP}, note};

        CRUCIBLE_TEST_ASSERT(kTest, note.refusal().is_none() && queue.size() == 0u);
        CRUCIBLE_TEST_ASSERT(kTest, queue.total() == 0u);

        // The queue never reads a region, so default nodes stand in for the
        // published regions.  Each push names a node and a key of its own.
        // Past the bound, each push takes out the oldest region and gives its
        // key, and the total keeps counting while the retention does not.
        ::fixy::FixedArray<::fixy::Option<Key>, OVERRUN> keys{};
        for (const ::fixy::Index<OVERRUN> number : keys.indices()) {
            const uint32_t i = static_cast<uint32_t>(number.raw());
            const Key key = numbers.insert(i).expect("the map has a slot for each push");
            keys.set(number, ::fixy::some(key));
            const crucible::QueuePush<Key> pushed = queue.push(stage, mint_region_node(alloc, arena), key);
            if (i < CAP) {
                CRUCIBLE_TEST_ASSERT(kTest, pushed.pushed_out.is_none() && "a free entry held no region");
                CRUCIBLE_TEST_ASSERT(kTest, queue.total() == i + 1);
                CRUCIBLE_TEST_ASSERT(kTest, queue.size() == i + 1);
                CRUCIBLE_TEST_ASSERT(kTest, queue.at(stage, 0) == key && "age 0 is the newest");
                continue;
            }
            const ::fixy::Index<OVERRUN> oldest = ::fixy::Index<OVERRUN>::check(i - CAP).expect("a push before it");
            CRUCIBLE_TEST_ASSERT(kTest, pushed.pushed_out.is_some() && pushed.pushed_out == keys.at(oldest));
        }

        CRUCIBLE_TEST_ASSERT(kTest, queue.total() == OVERRUN);
        CRUCIBLE_TEST_ASSERT(kTest, queue.size() == CAP && "retention must stop at the bound");
        for (uint32_t age = 0; age < CAP; ++age) {
            const ::fixy::Index<OVERRUN> pushed =
                ::fixy::Index<OVERRUN>::check(OVERRUN - 1 - age).expect("an age below the bound");
            CRUCIBLE_TEST_ASSERT(kTest, keys.at(pushed) == ::fixy::some(queue.at(stage, age))
                                            && "the bound keeps the newest CAP, in order");
        }

        ::fixy::check::pass(kTest,
                            "  uncompiled_queue_bounded:                  "
                            "PASSED (pushed={}, retained={})\n",
                            static_cast<unsigned long long>(queue.total()), queue.size());
    });
}

// The capacity of the queue is a limit of the pipeline.  A queue of three
// keeps the three newest regions and drops each older one.  A queue of zero
// keeps no region and only counts.  The reads run in a job, as above.
void test_uncompiled_queue_refuses_past_its_capacity() {
    run_publish_job([](BackgroundThread::PublishStageView&, BackgroundThread::PublishStage const& stage) noexcept {
        using Count = ::fixy::Quantity<::fixy::unit::Element, uint32_t>;
        const auto alloc = ::foundation::effects::testing::test().alloc;
        // The queues keep the address of each node, so the nodes come from
        // an arena that outlives the queues.
        ::fixy::BumpArena<crucible::DagArena> arena = ::fixy::mint_bump_arena<crucible::DagArena>(
            ::fixy::Quantity<::fixy::unit::Byte, std::size_t>{std::size_t{1} << 12});
        auto numbers = ::fixy::mint_slot_map<uint32_t, QueueKeys>(alloc, Count{8});
        using Key = decltype(numbers)::key_type;
        ::fixy::FixedArray<::fixy::Option<Key>, 8> keys{};
        ::fixy::TakeNote note{};
        KeyQueue<Key> three{alloc, Count{3}, note};
        KeyQueue<Key> none{alloc, Count{0}, note};
        CRUCIBLE_TEST_ASSERT(kTest, note.refusal().is_none() && three.capacity() == 3 && none.capacity() == 0);
        for (const ::fixy::Index<8> position : keys.indices()) {
            const crucible::DagRef<crucible::RegionNode> node = mint_region_node(alloc, arena);
            const Key key = numbers.insert(static_cast<uint32_t>(position.raw())).expect("the map has eight slots");
            keys.set(position, ::fixy::some(key));
            static_cast<void>(three.push(stage, node, key));
            CRUCIBLE_TEST_ASSERT(kTest, none.push(stage, node, key).pushed_out.is_none()
                                            && "a queue of no entry takes no region out");
        }
        CRUCIBLE_TEST_ASSERT(kTest, three.total() == 8 && three.size() == 3);
        for (uint32_t age = 0; age < 3; ++age) {
            const ::fixy::Index<8> pushed = ::fixy::Index<8>::check(7u - age).expect("an age below three");
            CRUCIBLE_TEST_ASSERT(kTest, keys.at(pushed) == ::fixy::some(three.at(stage, age)));
        }
        CRUCIBLE_TEST_ASSERT(kTest, none.total() == 8 && none.size() == 0);
        ::fixy::check::pass(kTest, "  uncompiled_queue_refuses_past_its_capacity: PASSED\n");
    });
}

// True when a walk of the entries of the queue finds the key.  It is the
// oracle of UncompiledRegionQueue::holds.  Complexity: O(Q) for Q entries.
template <class Key>
bool walk_finds(KeyQueue<Key> const& queue, BackgroundThread::PublishStage const& stage, Key key) {
    for (uint32_t age = 0; age < queue.size(); ++age) {
        if (queue.at(stage, age) == key) return true;
    }
    return false;
}

// The answer of the queue for each push, with a push after each check.  The
// region of the push with capacity - 1 pushes after it is held, and the one
// with capacity pushes after it left the queue.
void check_queue_against_its_walk(BackgroundThread::PublishStage const& stage,
                                  ::fixy::Quantity<::fixy::unit::Element, uint32_t> capacity) {
    constexpr uint32_t PUSHES = 2u * crucible::PipelineLimits::DEFAULT_UNCOMPILED_QUEUE + 5u;
    const auto alloc = ::foundation::effects::testing::test().alloc;
    ::fixy::BumpArena<crucible::DagArena> arena = ::fixy::mint_bump_arena<crucible::DagArena>(
        ::fixy::Quantity<::fixy::unit::Byte, std::size_t>{std::size_t{1} << 16});
    auto numbers =
        ::fixy::mint_slot_map<uint32_t, QueueKeys>(alloc, ::fixy::Quantity<::fixy::unit::Element, uint32_t>{PUSHES});
    using Key = decltype(numbers)::key_type;
    ::fixy::TakeNote note{};
    KeyQueue<Key> queue{alloc, capacity, note};
    CRUCIBLE_TEST_ASSERT(kTest, note.refusal().is_none());
    ::fixy::FixedArray<crucible::QueuedRegion, PUSHES> pushes{};
    ::fixy::FixedArray<::fixy::Option<Key>, PUSHES> keys{};
    for (const ::fixy::Index<PUSHES> position : pushes.indices()) {
        CRUCIBLE_TEST_ASSERT(kTest, !queue.holds(stage, pushes.at(position)) && "no queue holds the region of no push");
        const Key key =
            numbers.insert(static_cast<uint32_t>(position.raw())).expect("the map has a slot for each push");
        keys.set(position, ::fixy::some(key));
        crucible::QueuePush<Key> pushed = queue.push(stage, mint_region_node(alloc, arena), key);
        // The push takes out the region of the push capacity pushes before it.
        // The value of a key is the number of its push.
        const bool takes_out = capacity.raw() != 0 && position.raw() >= capacity.raw();
        CRUCIBLE_TEST_ASSERT(kTest, pushed.pushed_out.is_some() == takes_out);
        CRUCIBLE_TEST_ASSERT(kTest, pushed.pushed_out.is_none_or([&numbers, &position, capacity](Key out) noexcept {
            return *numbers.get(out).expect("the map keeps each key") == position.raw() - capacity.raw();
        }));
        static_cast<void>(pushes.exchange(position, std::move(pushed.queued)));
        uint32_t held = 0;
        for (const ::fixy::Index<PUSHES> earlier : pushes.indices()) {
            if (earlier.raw() > position.raw()) break;
            crucible::QueuedRegion const& queued = pushes.at(earlier);
            const bool is_held = queue.holds(stage, queued);
            const Key earlier_key = ::fixy::Option<Key>{keys.at(earlier)}.expect("each push below has a key");
            CRUCIBLE_TEST_ASSERT(kTest, is_held == walk_finds(queue, stage, earlier_key));
            CRUCIBLE_TEST_ASSERT(kTest, is_held == (position.raw() - earlier.raw() < capacity.raw()));
            held += is_held ? 1u : 0u;
        }
        CRUCIBLE_TEST_ASSERT(kTest, held == queue.size());
    }
}

// The count of a push answers what a walk of the slots answers, for each push
// and past the capacity of the queue.  A queue of zero holds no region.
void test_uncompiled_queue_answers_as_its_walk() {
    run_publish_job([](BackgroundThread::PublishStageView&, BackgroundThread::PublishStage const& stage) noexcept {
        using Count = ::fixy::Quantity<::fixy::unit::Element, uint32_t>;
        check_queue_against_its_walk(stage, Count{0});
        check_queue_against_its_walk(stage, Count{1});
        check_queue_against_its_walk(stage, Count{3});
        check_queue_against_its_walk(stage, Count{crucible::PipelineLimits::DEFAULT_UNCOMPILED_QUEUE});
    });
    ::fixy::check::pass(kTest, "  uncompiled_queue_answers_as_its_walk:      PASSED\n");
}

// The push itself, as a call result.  The plugin does not read through the call,
// so the test below can read a push after a move out of it, which is its probe.
[[nodiscard]] crucible::QueuedRegion& through(crucible::QueuedRegion& queued) noexcept { return queued; }

// A move of a QueuedRegion leaves its source with no push, so one push stands in
// one place.  Each case moves a push and then asks the queue for the source and
// for the target.
//
// One push goes by the move assignment, and the other one by the move
// constructor.  An exchange assigns each slot that it leaves, so it shows no
// source.
void test_moved_push_leaves_no_push_in_its_source() {
    run_publish_job([](BackgroundThread::PublishStageView&, BackgroundThread::PublishStage const& stage) noexcept {
        using Count = ::fixy::Quantity<::fixy::unit::Element, uint32_t>;
        const auto alloc = ::foundation::effects::testing::test().alloc;
        ::fixy::BumpArena<crucible::DagArena> arena = ::fixy::mint_bump_arena<crucible::DagArena>(
            ::fixy::Quantity<::fixy::unit::Byte, std::size_t>{std::size_t{1} << 12});
        auto numbers = ::fixy::mint_slot_map<uint32_t, QueueKeys>(alloc, Count{4});
        using Key = decltype(numbers)::key_type;
        ::fixy::TakeNote note{};
        KeyQueue<Key> queue{alloc, Count{4}, note};
        CRUCIBLE_TEST_ASSERT(kTest, note.refusal().is_none());
        auto push_new = [&queue, &stage, &arena, &numbers, alloc](uint32_t number) {
            return queue
                .push(stage, mint_region_node(alloc, arena),
                      numbers.insert(number).expect("the map has a slot for each push"))
                .queued;
        };

        // A move assignment and a move construction each take the push out of
        // the source, so a read of the source after the move finds none.
        crucible::QueuedRegion assigned_from = push_new(0);
        crucible::QueuedRegion constructed_from = push_new(1);
        auto const has_push = [&queue, &stage](crucible::QueuedRegion const& queued) noexcept {
            CRUCIBLE_TEST_ASSERT(kTest, queue.holds(stage, queued) == queued.node().is_some());
            return queued.node().is_some();
        };
        crucible::QueuedRegion assigned{};
        assigned = std::move(through(assigned_from));
        crucible::QueuedRegion const constructed{std::move(through(constructed_from))};
        CRUCIBLE_TEST_ASSERT(kTest, has_push(assigned) && has_push(constructed));
        CRUCIBLE_TEST_ASSERT(kTest, !has_push(through(assigned_from)) && !has_push(through(constructed_from)));

        // An exchange of two slots keeps the two pushes, each one time.
        ::fixy::FixedArray<crucible::QueuedRegion, 2> pair{};
        static_cast<void>(pair.exchange(::fixy::index<0>(), push_new(2)));
        static_cast<void>(pair.exchange(::fixy::index<1>(), push_new(3)));
        const crucible::RegionLink first = pair.at(::fixy::index<0>()).node();
        const crucible::RegionLink second = pair.at(::fixy::index<1>()).node();
        crucible::QueuedRegion taken = pair.exchange(::fixy::index<0>(), crucible::QueuedRegion{});
        CRUCIBLE_TEST_ASSERT(kTest, !queue.holds(stage, pair.at(::fixy::index<0>())));
        static_cast<void>(pair.exchange(::fixy::index<0>(), pair.exchange(::fixy::index<1>(), std::move(taken))));
        CRUCIBLE_TEST_ASSERT(kTest, ::fixy::same_target(pair.at(::fixy::index<0>()).node(), second));
        CRUCIBLE_TEST_ASSERT(kTest, ::fixy::same_target(pair.at(::fixy::index<1>()).node(), first));
        for (crucible::QueuedRegion const& queued : pair)
            CRUCIBLE_TEST_ASSERT(kTest, queue.holds(stage, queued));
    });
    ::fixy::check::pass(kTest, "  moved_push_leaves_no_push_in_its_source:   PASSED\n");
}

}  // namespace

}  // namespace test_background_thread_run_in_row

#include "test_background_thread_run_in_row_drain.cpp"
#include "test_background_thread_run_in_row_publish.cpp"

int main() {
    using namespace test_background_thread_run_in_row;
    ::fixy::report(::fixy::Sink::Out, "test_background_thread_run_in_row — effect-row fence\n");
    test_t01_required_row_pinned();
    test_t02_context_matrix();
    test_t03_api_surface_pinned();
    test_t04_runtime_smoke();

    test_cross_fence_consistency();
    test_concurrent_spsc_drain();
    test_large_batch_drain();
    test_rearm_cycle();
    // These run last because they seal the global schema and kernel tables,
    // which every group above deliberately avoids.
    test_uncompiled_queue_is_bounded();
    test_uncompiled_queue_refuses_past_its_capacity();
    test_uncompiled_queue_answers_as_its_walk();
    test_moved_push_leaves_no_push_in_its_source();
    test_limits_refuse_what_passes_them(::fixy::TestRunnerCtx{::foundation::effects::testing::test()});
    test_reset_drops_inflight_regions();
    test_reset_applies_at_its_point();
    test_mark_keeps_an_unapplied_restart();
    test_reset_skips_the_stale_backlog();
    test_works_in_flight_match_their_bound();
    test_published_regions_keep_their_hashes();
    test_long_run_keeps_its_scratch();
    test_overflow_build_leaves_tail();
    test_opaque_op_builds();
    test_meta_out_of_order_refuses_the_build();
    test_unpublished_meta_refuses_the_build();
    test_a_notice_stops_at_the_floor_behind_the_work();
    test_scalars_past_the_slots_refuse_the_build();
    test_raw_entries_past_the_ladder_refuse_the_build();
    test_each_storage_gets_a_slot();
    test_publish_stage_releases_in_order();
    test_pipeline_releases_after_overflow();
    test_built_graph_owns_its_metadata();
    test_build_and_release_pass_two_to_the_32();
    test_scalars_of_an_op_with_no_tensors();
    test_publish_adds_no_block_to_the_region_arena();
    test_publish_writes_each_field_of_a_plan();
    test_region_bytes_beside_a_publish();
    test_store_releases_what_left_the_queue();
    test_sweep_releases_known_regions();
    test_sweep_waits_for_no_write();
    test_region_handed_again_keeps_no_old_mark();
    test_kept_region_keeps_no_old_mark();
    test_lease_keeps_region_until_its_end();
    test_second_lease_keeps_region_until_its_end();
    test_sweep_matches_a_walk_of_each_region();

    ::fixy::check::pass(kTest, "test_background_thread_run_in_row: 38 groups, all passed\n");
    return 0;
}
