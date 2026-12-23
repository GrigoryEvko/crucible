// The watch of the outputs of one replayed iteration
// (Vigil::start_output_watch), driven through dispatch_op.  A front end asks
// it which slot of the region holds the storage of a tensor that the
// iteration gave, such as the tensor that a forward returned.
//
// The watch answers for each output of the watched iteration, and the slot is
// the slot of that output in the region.  It gives no slot for a storage of
// another iteration, for an iteration that the Vigil records, and for a watch
// of two iterations, which holds more outputs than the region.  The replay of
// a watched op is the replay of each op: the loop goes on with no divergence.

#include "vigil_dispatch.h"

#include <crucible/Vigil.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/effects/Effect.h>
#include "vigil_harness.h"

#include <cstdint>

namespace {

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

}  // namespace

using namespace crucible;

namespace test_vigil_dispatch {
namespace {

// The key of the storage of the output of an op of an iteration.
[[nodiscard]] StorageKey output_key(uint32_t iter, uint32_t op_index) {
    return storage_key(make_meta(fake_ptr(iter, op_index)));
}

// The slot of the output of the op of the replayed region at op_index.
[[nodiscard]] SlotId region_slot(Vigil const& vigil, uint32_t op_index) {
    return vigil.context()
        .with_active_region([op_index](RegionNode const& region) noexcept {
            return *region.op_at(op_index).output_slot_ids().get(0).expect("each op of the loop has one output");
        })
        .expect("the Vigil replays a region");
}

// Dispatches one whole iteration, which the Vigil replays.
void replay_iteration(Vigil& vigil, uint32_t iter) {
    for (uint32_t op_index = 0; op_index < NUM_OPS; ++op_index) {
        const OpData made = make_op(iter, op_index);
        const DispatchResult result = crucible::test::dispatch_synthetic(vigil, made.entry, made.metas, made.n_metas);
        CRUCIBLE_TEST_ASSERT(kTest, result.is_compiled() && "the Vigil replays each op of the loop");
        CRUCIBLE_FATAL_INVARIANT(crucible::test::compiled_op_index_of(result) == OpIndex{op_index});
    }
}

// The count of the outputs of an iteration that the last watch knows.
[[nodiscard]] uint32_t count_known(Vigil& vigil, uint32_t iter) {
    const VigilFgCtx fg = vigil.mint_producer_context();
    uint32_t known = 0;
    for (uint32_t op_index = 0; op_index < NUM_OPS; ++op_index) {
        if (vigil.find_watched_slot(fg, output_key(iter, op_index)).is_some()) ++known;
    }
    return known;
}

}  // namespace

void test_output_watch_names_the_slot_of_each_output() {
    Vigil vigil = mint_vigil(::fixy::InitLoadCtx{::foundation::effects::testing::init()}, {});
    const VigilFgCtx fg = vigil.mint_producer_context();

    // A watch while the Vigil records keeps no output.
    vigil.start_output_watch(fg);
    feed_record(vigil, 0);
    vigil.end_output_watch(fg);
    CRUCIBLE_TEST_ASSERT(kTest, count_known(vigil, 0) == 0);

    feed_record(vigil, 1);
    feed_trigger(vigil, 2);
    crucible::test::flush_and_wait_region_published(kTest, vigil);
    align_and_activate(vigil, 3);

    vigil.start_output_watch(fg);
    replay_iteration(vigil, 4);
    vigil.end_output_watch(fg);
    for (uint32_t op_index = 0; op_index < NUM_OPS; ++op_index) {
        const SlotId found =
            vigil.find_watched_slot(fg, output_key(4, op_index)).expect("the watch knows each output of its iteration");
        CRUCIBLE_TEST_ASSERT(kTest, found == region_slot(vigil, op_index));
    }

    // The watch ended, so the outputs of the next iteration are unknown, and
    // the outputs of the watched one stay known.
    replay_iteration(vigil, 5);
    CRUCIBLE_TEST_ASSERT(kTest, count_known(vigil, 5) == 0);
    CRUCIBLE_TEST_ASSERT(kTest, count_known(vigil, 4) == NUM_OPS);

    // A watch of two iterations misses outputs, so it answers nothing.
    vigil.start_output_watch(fg);
    replay_iteration(vigil, 6);
    replay_iteration(vigil, 7);
    vigil.end_output_watch(fg);
    CRUCIBLE_TEST_ASSERT(kTest, count_known(vigil, 6) == 0 && count_known(vigil, 7) == 0);

    CRUCIBLE_TEST_ASSERT(kTest, vigil.diverged_count() == 0 && "a watch changes no replay");
    ::fixy::check::pass(kTest, "  output_watch_names_the_slot_of_each_output: PASSED\n");
}

}  // namespace test_vigil_dispatch
