#pragma once

// The shared part of test_vigil: the context of the test, the rig of the
// divergence tests, which the tests of the producer role use too, and the
// tests of each group.  The persistence test and main are in test_vigil.cpp.
// Each other source file of the test holds one group of tests, and
// test_vigil.cpp or test_vigil_depth_divergence_metadata.cpp includes it by
// name.

#include <crucible/Vigil.h>
#include <fixy/Ctx.h>
#include <foundation/effects/Effect.h>

#include <cstdint>

// The context of the test, which each check of the Check family takes.
inline constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

// ─────────────────────────────────────────────────────────────────────
// A divergence must leave no published region behind
//
// While the context is compiled, dispatch_op takes the replay branch and
// never reads the publication slot.  A region the background thread
// publishes during that window therefore sits there unobserved.  It was cut
// from entries recorded before the divergence, so a divergence that leaves
// it in place hands it to the very next dispatch, which starts aligning
// against the trace the divergence just invalidated.  Alignment records
// nothing, so the background thread never receives the new trace either.
//
// The window opens deterministically below.  The ring is stuffed through
// record_op while the context is compiled, so the background thread
// publishes a second region the foreground cannot see.  flush() then leaves
// the ring empty and the background thread idle, and the diverging op is
// deliberately not recorded, so no further region can appear between the
// divergence and the dispatch that follows it.
// ─────────────────────────────────────────────────────────────────────
namespace divrig {

inline constexpr uint32_t NUM_OPS = 8;
inline constexpr uint32_t K = crucible::Vigil::ALIGNMENT_K;

inline constexpr crucible::SchemaHash SCHEMA[NUM_OPS] = {
    crucible::SchemaHash{0x100}, crucible::SchemaHash{0x101}, crucible::SchemaHash{0x102}, crucible::SchemaHash{0x103},
    crucible::SchemaHash{0x104}, crucible::SchemaHash{0x105}, crucible::SchemaHash{0x106}, crucible::SchemaHash{0x107}};
inline constexpr crucible::ShapeHash SHAPE[NUM_OPS] = {
    crucible::ShapeHash{0x200}, crucible::ShapeHash{0x201}, crucible::ShapeHash{0x202}, crucible::ShapeHash{0x203},
    crucible::ShapeHash{0x204}, crucible::ShapeHash{0x205}, crucible::ShapeHash{0x206}, crucible::ShapeHash{0x207}};

// A schema that appears in no region, so the divergence it causes finds no
// alternate in the region cache and falls through to the recording reset.
inline constexpr crucible::SchemaHash FOREIGN_SCHEMA = crucible::SchemaHash{0x9999};

struct OpData {
    crucible::TraceRing::Entry entry{};
    ::fixy::FixedArray<crucible::TensorMeta, 2> metas{};
    uint16_t n_metas = 0;
};

OpData op_at(uint32_t iter, uint32_t op_idx);

// Two whole iterations and one signature-length head, which is the shortest
// input that makes the detector confirm a boundary and publish a region.  Each op has the
// flags.
void feed_one_region(crucible::Vigil& vigil, uint32_t first_iter, crucible::OpFlags flags = {});

}  // namespace divrig

namespace test_vigil {

// A divergence drops what the foreground has not observed
// (test_vigil_divergence.cpp).
void test_divergence_drops_the_unobserved_region();
void test_divergence_drops_the_regions_of_the_backlog();
void test_divergence_drops_a_half_finished_alignment();
void test_rollback_drops_the_region_in_the_slot();
void test_rollback_drops_the_region_on_its_way();
void test_rollback_closes_an_open_alignment();
void test_region_store_stays_bounded();
void test_small_region_store_discards_and_counts();
void test_full_region_store_sweeps_again();
void test_full_region_store_counts_each_drop();
void test_divergence_leaves_no_stale_active_region();
void test_same_region_keeps_the_alignment();

// The producer role and its counters (test_vigil_producer.cpp).
void test_record_op_claims_the_producer_role();
void test_counters_count_the_recorded_op();
void test_each_record_moves_the_head_by_one_op();
void test_foreground_reads_the_iteration_count();

// A region keeps the tensor metadata that the foreground recorded, after the
// foreground writes over the metadata log (test_vigil_metadata.cpp).
void test_region_keeps_its_metadata_after_the_log_wraps();

// The depth of each op goes from the dispatch to the region, and the record
// stack counts the open nests (test_vigil_depth.cpp).
void test_region_keeps_the_depth_of_each_op();
void test_region_keeps_the_depth_past_a_growth_of_the_held_ops();
void test_op_nest_counts_the_open_records();
void test_unrecorded_op_gives_its_opaque_op();
void test_a_nest_dispatches_its_op_at_its_depth();
void test_opaque_op_builds_a_region();
void test_replay_diverges_at_the_close_of_a_nest();
void test_raise_in_each_iteration_after_a_replay_replays_the_opaque_op();

// The data address of an external slot follows the live op of each
// iteration (test_vigil_external.cpp).
void test_external_follows_the_live_op();
void test_views_of_an_external_bind_its_storage();
void test_internal_slot_of_a_nest_keeps_its_pool_bytes();
void test_register_external_checks_the_plan();
void test_an_input_with_no_address_empties_its_slot();
void test_a_second_reader_with_no_address_empties_the_slot();
void test_a_reader_of_a_written_external_binds_its_slot();
void test_a_start_in_the_middle_gives_no_recorded_storage();
void test_an_external_waits_for_its_reader_in_each_iteration();

// Each thread of the pipeline of a Vigil has its name
// (test_vigil_thread_names.cpp).
void test_each_pipeline_thread_has_its_name();

}  // namespace test_vigil
