// Integration tests for compiled replay across the whole pipeline, from
// the trace ring through the background thread and back out of
// dispatch_op.  Nothing here is mocked, so a failure can come from any
// stage and the assertions say which one.
//
// The test is several source files that compile as one unit.  This file
// includes each other file by name, so the unit compiles the Vigil one time.
// Each file also parses alone (crucible_test of test/CMakeLists.txt):
//
//   vigil_dispatch.h                      the shared part
//   this file                             the compile-time checks and main
//   ..._ops.cpp                           the synthetic op stream and its
//                                         helpers
//   ..._threads.cpp                       the producer thread gate
//   ..._replay.cpp                        replay, divergence and recovery
//   ..._alignment.cpp                     the alignment to the head of a
//                                         published region
//   ..._pool.cpp                          the pool behind the replay
//   ..._pure.cpp                          dispatch_op_pure against
//                                         dispatch_op
//   ..._pure_recovery.cpp                 dispatch_op_pure through a
//                                         divergence and a recovery
//   ..._built.cpp                         dispatch_built_op against
//                                         dispatch_op
//   ..._scalars.cpp                       the data scalars of a replayed
//                                         region
//   ..._watch.cpp                        the watch of the outputs of an
//                                         iteration
//
// test_vigil_dispatch_tails.cpp is a program of its own, with the tail of an op
// and the full rings.

#include "vigil_dispatch.h"

#include <crucible/Vigil.h>
#include <fixy/Ctx.h>
#include <foundation/effects/Ctx.h>
#include <foundation/effects/Effect.h>
#include <fixy/Core.h>
#include <fixy/check/Check.h>
#include <cstdint>
#include <cstdio>

using namespace crucible;

namespace test_vigil_dispatch {

// True when a call of dispatch_op_pure with a context of type Ctx compiles.
template <class Ctx>
concept can_dispatch_pure_with =
    requires(Vigil& vigil, Ctx const& ctx, ValidatedOp const& op) { vigil.dispatch_op_pure(ctx, op); };

namespace {
struct Stranger {};
}  // namespace

// Only the context of a Vigil's producer claim passes.  The unbranded
// foreground context has the empty row too, so its refusal shows that the
// brand, and not the row alone, is what the entry asks for.
static_assert(can_dispatch_pure_with<VigilFgCtx>);
static_assert(!can_dispatch_pure_with<::fixy::HotFgCtx>);
static_assert(!can_dispatch_pure_with<decltype(::foundation::effects::testing::foreground<Stranger>())>);
static_assert(!can_dispatch_pure_with<::fixy::BgLoadCtx>);
static_assert(!can_dispatch_pure_with<::fixy::BgDrainCtx>);
static_assert(!can_dispatch_pure_with<::fixy::InitLoadCtx>);
static_assert(!can_dispatch_pure_with<::fixy::TestRunnerCtx>);

// The doors of a result are constexpr.  A recorded result gives no compiled
// step, so it gives no position of an op.  The result fits one register.
static_assert(DispatchResult::record().is_record() && !DispatchResult::record().is_compiled());
static_assert(DispatchResult::record().compiled().is_none());
static_assert(DispatchResult::record_divergence().status() == ReplayStatus::DIVERGED);
static_assert(DispatchResult::record_divergence().compiled().is_none());
static_assert(DispatchResult::record_into_region().enters_region() && !DispatchResult::record().enters_region());
static_assert(sizeof(DispatchResult) == 8);

}  // namespace test_vigil_dispatch

#include "test_vigil_dispatch_alignment.cpp"
#include "test_vigil_dispatch_built.cpp"
#include "test_vigil_dispatch_exits.cpp"
#include "test_vigil_dispatch_ops.cpp"
#include "test_vigil_dispatch_pool.cpp"
#include "test_vigil_dispatch_pure.cpp"
#include "test_vigil_dispatch_pure_recovery.cpp"
#include "test_vigil_dispatch_replay.cpp"
#include "test_vigil_dispatch_scalars.cpp"
#include "test_vigil_dispatch_threads.cpp"
#include "test_vigil_dispatch_watch.cpp"

int main() {
    using namespace test_vigil_dispatch;
    ::fixy::report(::fixy::Sink::Out, "test_vigil_dispatch:\n");
    ::fixy::TestRunnerCtx const test{::foundation::effects::testing::test()};
    test_second_producer_is_rejected(test);
    test_cold_gates_reject_a_context_on_another_thread(test);
    test_second_producer_gets_no_proof(test);
    test_second_thread_cannot_claim_the_brand(test);
    test_released_claim_lets_another_thread_claim(test);
    test_a_release_inside_a_nest_ends_the_process(test);
    test_try_claim_refuses_a_wrong_thread(test);
    test_dispatch_basic();
    test_dispatch_divergence();
    test_dispatch_recovery();
    test_dispatch_recovery_after_a_divergence_at_another_op();
    test_switch_to_a_cached_region_makes_it_active();
    test_alignment_continues_inside_the_matched_ops();
    test_alignment_ends_after_its_bound();
    test_equal_iterations_after_an_alignment_with_no_match_replay();
    test_alignment_bound_returns_to_replay();
    test_a_region_is_one_forward();
    test_a_replayed_forward_wakes_no_drain();
    test_a_region_of_one_op_is_one_forward();
    test_a_forward_that_raises_keeps_its_region();
    test_a_region_past_the_exit_gives_way();
    test_an_exit_inside_a_training_iteration_replays_on();
    test_models_that_take_turns_keep_their_regions();
    test_marks_right_after_an_exit_keep_the_region();
    test_a_model_that_changes_gets_a_new_region();
    test_a_watched_forward_compares_its_reads();
    test_one_storage_in_two_slots_is_no_divergence();
    test_a_model_that_returns_early_gets_a_new_region();
    test_many_models_in_turns_replay();
    test_a_teacher_leaves_its_iteration_whole();
    test_a_branch_switches_to_a_region_of_many_slots();
    test_a_loop_before_the_first_forward_gives_way();
    test_only_a_region_of_the_caller_starts_a_first_forward();
    test_a_change_of_the_eager_word_ends_a_pause();
    test_dispatch_data_flow();
    test_dispatch_pool_bounds();
    test_dispatch_pure_matches_dispatch_op();
    test_dispatch_built_matches_dispatch_op();
    test_dispatch_built_compares_the_tensors();
    test_dispatch_pure_divergence_and_recovery();
    test_dispatch_binds_each_data_scalar();
    test_an_alignment_keeps_the_scalars_of_the_ops_that_it_matched();
    test_an_alignment_with_equal_first_ops_keeps_the_last_ones();
    test_a_switch_of_region_keeps_the_scalars_of_the_iteration();
    test_output_watch_names_the_slot_of_each_output();
    test_output_watch_keeps_the_requests_of_its_iteration();
    ::fixy::check::pass(kTest, "test_vigil_dispatch: all tests passed\n");
    return 0;
}
