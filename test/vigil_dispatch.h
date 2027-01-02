#pragma once

// The shared part of test_vigil_dispatch and test_vigil_dispatch_tails: the
// context of the test, the synthetic op stream, the helpers that feed it to a
// Vigil, and the tests of each group.  The helpers are in
// test_vigil_dispatch_ops.cpp, which both programs include by name.  Each other
// source file holds one group of tests.  test_vigil_dispatch_tails.cpp is a
// program with a main of its own, and test_vigil_dispatch.cpp includes each other
// group by name.

#include <crucible/Vigil.h>
#include <fixy/Ctx.h>
#include <fixy/os/Time.h>
#include <foundation/effects/Effect.h>

#include <cstdint>

// The context of the test, which each check of the Check family takes.
inline constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

namespace test_vigil_dispatch {

inline constexpr uint32_t NUM_OPS = 8;
inline constexpr uint32_t K = crucible::Vigil::ALIGNMENT_K;

inline constexpr crucible::SchemaHash SCHEMA[NUM_OPS] = {
    crucible::SchemaHash{0x100}, crucible::SchemaHash{0x101}, crucible::SchemaHash{0x102}, crucible::SchemaHash{0x103},
    crucible::SchemaHash{0x104}, crucible::SchemaHash{0x105}, crucible::SchemaHash{0x106}, crucible::SchemaHash{0x107}};
inline constexpr crucible::ShapeHash SHAPE[NUM_OPS] = {
    crucible::ShapeHash{0x200}, crucible::ShapeHash{0x201}, crucible::ShapeHash{0x202}, crucible::ShapeHash{0x203},
    crucible::ShapeHash{0x204}, crucible::ShapeHash{0x205}, crucible::ShapeHash{0x206}, crucible::ShapeHash{0x207}};

struct OpData {
    crucible::TraceRing::Entry entry{};
    ::fixy::FixedArray<crucible::TensorMeta, 2> metas{};
    uint16_t n_metas = 0;
};

void* fake_ptr(uint32_t iter, uint32_t op);
crucible::TensorMeta make_meta(void* data_ptr);
OpData make_op(uint32_t iter, uint32_t op_idx);
void feed_record(crucible::Vigil& vigil, uint32_t iter);
void feed_trigger(crucible::Vigil& vigil, uint32_t iter);

// Callers get back an engine sitting at position 0 and ready for whole
// compiled iterations.
//
// Reaching that state takes two phases.  The first K ops still return
// RECORD: each one extends a sliding-window match against the head of
// the region, and only the last of them confirms the match and
// activates.  The remaining ops of that iteration then run compiled,
// which is what leaves the engine back at position 0.
void align_and_activate(crucible::Vigil& vigil, uint32_t iter);

// The producer thread gate (test_vigil_dispatch_threads.cpp).  Each refusal
// runs in a child process, so main runs these first, while the test process
// has one thread.
void test_second_producer_is_rejected(::fixy::TestRunnerCtx const& test);
void test_cold_gates_reject_a_context_on_another_thread(::fixy::TestRunnerCtx const& test);
void test_second_producer_gets_no_proof(::fixy::TestRunnerCtx const& test);
void test_second_thread_cannot_claim_the_brand(::fixy::TestRunnerCtx const& test);
void test_released_claim_lets_another_thread_claim(::fixy::TestRunnerCtx const& test);
void test_a_release_inside_a_nest_ends_the_process(::fixy::TestRunnerCtx const& test);
void test_try_claim_refuses_a_wrong_thread(::fixy::TestRunnerCtx const& test);

// Replay, divergence and recovery through dispatch_op
// (test_vigil_dispatch_replay.cpp).
void test_dispatch_basic();
void test_dispatch_divergence();
void test_dispatch_recovery();
void test_dispatch_recovery_after_a_divergence_at_another_op();
void test_switch_to_a_cached_region_makes_it_active();

// The alignment to the head of a published region
// (test_vigil_dispatch_alignment.cpp).
void test_alignment_continues_inside_the_matched_ops();
void test_alignment_ends_after_its_bound();
void test_equal_iterations_after_an_alignment_with_no_match_replay();
void test_alignment_bound_returns_to_replay();

// The entry and the exit of a forward (test_vigil_dispatch_exits.cpp).
void test_a_region_is_one_forward();
void test_a_replayed_forward_wakes_no_drain();
void test_a_region_of_one_op_is_one_forward();
void test_a_forward_that_raises_keeps_its_region();
void test_a_region_past_the_exit_gives_way();
void test_an_exit_inside_a_training_iteration_replays_on();
void test_models_that_take_turns_keep_their_regions();
void test_marks_right_after_an_exit_keep_the_region();
void test_a_model_that_changes_gets_a_new_region();
void test_a_model_that_returns_early_gets_a_new_region();
void test_a_watched_forward_compares_its_reads();
void test_one_storage_in_two_slots_is_no_divergence();
void test_many_models_in_turns_replay();
void test_a_teacher_leaves_its_iteration_whole();
void test_a_branch_switches_to_a_region_of_many_slots();
void test_a_loop_before_the_first_forward_gives_way();
void test_only_a_region_of_the_caller_starts_a_first_forward();
void test_a_change_of_the_eager_word_ends_a_pause();

// The pool behind the compiled iterations (test_vigil_dispatch_pool.cpp).
void test_dispatch_data_flow();
void test_dispatch_pool_bounds();

// dispatch_op_pure (test_vigil_dispatch_pure.cpp and
// test_vigil_dispatch_pure_recovery.cpp).
void test_dispatch_pure_matches_dispatch_op();
void test_dispatch_built_matches_dispatch_op();
void test_dispatch_built_compares_the_tensors();
void test_dispatch_pure_divergence_and_recovery();

// The data scalars of a replayed region (test_vigil_dispatch_scalars.cpp).
void test_dispatch_binds_each_data_scalar();
void test_an_alignment_keeps_the_scalars_of_the_ops_that_it_matched();
void test_an_alignment_with_equal_first_ops_keeps_the_last_ones();
void test_a_switch_of_region_keeps_the_scalars_of_the_iteration();

// The tail of an op and the full rings (test_vigil_dispatch_tails.cpp).  Each
// refusal runs in a child process, so the main of that program runs the refusals
// first.
void test_an_op_of_a_tail_with_no_live_tail_is_refused(::fixy::TestRunnerCtx const& test);
void test_an_aligned_op_with_no_live_tail_is_refused(::fixy::TestRunnerCtx const& test);
void test_a_live_tail_that_the_region_does_not_bind_is_refused(::fixy::TestRunnerCtx const& test);
void test_a_second_live_tail_is_refused(::fixy::TestRunnerCtx const& test);
void test_dispatch_binds_each_scalar_of_a_tail();
void test_an_op_after_a_tail_has_no_tail();
void test_a_data_scalar_past_the_tail_is_counted();
void test_a_forward_with_more_tails_than_the_ring_gets_a_region();
void test_steps_with_more_tails_than_the_ring_give_a_region();
void test_a_refused_tail_counts_and_asks_the_drain_stage();
void test_a_full_trace_ring_tells_the_front_end();
void test_a_forward_past_the_log_gets_no_region();

// The watch of the outputs of an iteration (test_vigil_dispatch_watch.cpp).
void test_output_watch_names_the_slot_of_each_output();
void test_output_watch_keeps_the_requests_of_its_iteration();

}  // namespace test_vigil_dispatch
