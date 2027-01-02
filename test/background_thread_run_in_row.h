#pragma once

// The shared part of test_background_thread_run_in_row: the context of the
// test, the background load context of the tests, and the tests of each group.
// The checks of the row, the bounded queue and main are in
// test_background_thread_run_in_row.cpp.  Each other source file of the test
// holds one group of tests.

#include <crucible/BackgroundThread.h>
#include <fixy/Ctx.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Effect.h>

// The context of the test, which each check of the Check family takes.
inline constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

namespace test_background_thread_run_in_row {

// The background load context, over the source the test witness hands out.
[[nodiscard]] inline ::fixy::BgLoadCtx bg_load_ctx() noexcept {
    return ::fixy::BgLoadCtx{::foundation::effects::testing::bg()};
}

// The context of the pipeline thread, for a test that runs the pipeline on
// its own thread through run_in_row.
[[nodiscard]] inline ::crucible::PipelineCtx pipeline_ctx() noexcept {
    return ::foundation::effects::testing::on_thread<::crucible::PipelineThread>(bg_load_ctx());
}

// The context of the publish stage, for a test that publishes a region
// through publish_region.
[[nodiscard]] inline ::crucible::MakeRegionCtx make_region_ctx() noexcept {
    return ::foundation::effects::testing::on_thread<::fixy::concurrent::stage_thread<::crucible::MakeRegionStage>>(
        bg_load_ctx());
}

// The region of the parts after its packing, for a test that publishes a region of its own.
[[nodiscard]] inline ::crucible::PlannedRegion plan_parts(::crucible::BuiltRegion::Parts parts) {
    return ::crucible::PlannedRegion::pack(::foundation::effects::testing::test().alloc, std::move(parts));
}

// Publishes the region, in a job of the publish stage whose store has room for it.
inline void publish_planned(::crucible::BackgroundThread::PublishStageView& owner,
                            ::crucible::BackgroundThread::PublishStage const& stage,
                            ::crucible::PlannedRegion planned) {
    const bool is_taken =
        owner.publish_region(make_region_ctx(), stage, std::move(planned), ::crucible::StreamPoint{}, {}).is_none();
    CRUCIBLE_FATAL_INVARIANT(is_taken);
}

// The drain loop behind run_in_row
// (test_background_thread_run_in_row_drain.cpp).
void test_t04_runtime_smoke();
void test_concurrent_spsc_drain();
void test_large_batch_drain();
void test_rearm_cycle();

// The divergence reset and the publish stage
// (test_background_thread_run_in_row_publish.cpp).
void test_reset_drops_inflight_regions();
void test_reset_applies_at_its_point();
void test_mark_keeps_an_unapplied_restart();
void test_reset_skips_the_stale_backlog();
void test_works_in_flight_match_their_bound();
void test_published_regions_keep_their_hashes();
void test_long_run_keeps_its_scratch();
void test_limits_refuse_what_passes_them(::fixy::TestRunnerCtx const& test);

// The release of the metadata log, the copy of its records that a built
// graph holds, the bytes of the arena of a published region, the fields of its
// plan, the bytes of the store beside a publish, and the regions that the store
// releases (test_background_thread_run_in_row_meta.cpp).
void test_overflow_build_leaves_tail();
void test_opaque_op_builds();
void test_meta_out_of_order_refuses_the_build();
void test_unpublished_meta_refuses_the_build();
void test_a_notice_stops_at_the_floor_behind_the_work();
void test_scalars_past_the_slots_refuse_the_build();
void test_raw_entries_past_the_ladder_refuse_the_build();
void test_each_storage_gets_a_slot();
void test_publish_stage_releases_in_order();
void test_pipeline_releases_after_overflow();
void test_built_graph_owns_its_metadata();
void test_build_and_release_pass_two_to_the_32();
void test_scalars_of_an_op_with_no_tensors();
void test_publish_adds_no_block_to_the_region_arena();
void test_publish_writes_each_field_of_a_plan();
void test_region_bytes_beside_a_publish();
void test_store_releases_what_left_the_queue();

// The sweep of the region store with a foreground
// (test_background_thread_run_in_row_sweep.cpp).
void test_sweep_releases_known_regions();
void test_sweep_waits_for_no_write();
void test_region_handed_again_keeps_no_old_mark();
void test_kept_region_keeps_no_old_mark();
void test_lease_keeps_region_until_its_end();
void test_second_lease_keeps_region_until_its_end();
void test_sweep_matches_a_walk_of_each_region();

}  // namespace test_background_thread_run_in_row
