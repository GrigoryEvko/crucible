// dispatch_built_op of test_vigil_dispatch, against dispatch_op.
//
// dispatch_built_op builds the entry of an op in the slot of the ring or of
// the replay, from the source of a recording kernel.  It must reach the
// result that dispatch_op reaches for the same op.  The ops that it records
// give the same region as the ops that dispatch_op records, so the region
// replays the ops of both doors.  A replay leaves the head of the ring where
// it was, and a divergence goes to the same cold path as for dispatch_op.

#include "vigil_dispatch.h"

#include <crucible/ValidatedOp.h>
#include <crucible/Vigil.h>
#include "vigil_harness.h"
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/core/WindowStack.h>
#include <foundation/effects/Effect.h>

#include <cstdint>

namespace {

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

}  // namespace

using namespace crucible;

namespace test_vigil_dispatch {
namespace {

// Gives the op of the data to dispatch_built_op, as the record door of a
// kernel does: the records go into the window of a frame, and the build
// writes the fields of the entry other than its counts.  Never inlined, for
// the reason of dispatch_certified of test_harness.h.
[[nodiscard, gnu::noinline]] DispatchResult dispatch_built(Vigil& vigil, OpData const& data) {
    ::foundation::core::WindowStack<TensorMeta, 2> stack{};
    return stack.template with_foreign_window<2>(
        [&vigil, &data](auto run) noexcept {
            for (uint32_t position = 0; position < data.n_metas; ++position) {
                run.get_mut(position).match(
                    [&data, position](auto element) noexcept {
                        *element = data.metas.at(::fixy::Index<2>::check(position).expect("a record fits two slots"));
                    },
                    [] noexcept {});
            }
            return crucible::with_recorded_source<2>(
                std::move(run), OpRecordCounts{.inputs = data.entry.num_inputs, .outputs = data.entry.num_outputs},
                [&data](TraceRing::Entry& built, ::fixy::View<const TensorMeta>) noexcept { built = data.entry; },
                [&vigil](auto const& source) noexcept {
                    return vigil.dispatch_built_op(vigil.mint_producer_context(), source);
                });
        },
        []() noexcept -> DispatchResult { ::fixy::unreachable(); });
}

}  // namespace

void test_dispatch_built_matches_dispatch_op() {
    // The record mode: each built op takes one slot of the ring.
    {
        Vigil vigil = crucible::mint_vigil(::fixy::InitLoadCtx{::foundation::effects::testing::init()}, {});
        for (uint32_t i = 0; i < NUM_OPS; ++i) {
            uint64_t const before = vigil.ring_total_produced();
            DispatchResult const result = dispatch_built(vigil, make_op(0, i));
            CRUCIBLE_TEST_ASSERT(kTest, result.is_record() && vigil.ring_total_produced() == before + 1);
        }
    }

    // Two iterations of built ops give the region that the ops of dispatch_op
    // give, so the region replays the ops of the two doors.  A replay of a
    // built op leaves the head of the ring where it was.
    {
        Vigil vigil = crucible::mint_vigil(::fixy::InitLoadCtx{::foundation::effects::testing::init()}, {});
        for (uint32_t iter = 0; iter < 2; ++iter) {
            for (uint32_t i = 0; i < NUM_OPS; ++i) {
                CRUCIBLE_TEST_ASSERT(kTest, dispatch_built(vigil, make_op(iter, i)).is_record());
            }
        }
        feed_trigger(vigil, 2);
        crucible::test::flush_and_wait_region_published(kTest, vigil);

        for (uint32_t i = 0; i < K; ++i) {
            CRUCIBLE_TEST_ASSERT(kTest, dispatch_built(vigil, make_op(3, i)).is_record());
        }
        CRUCIBLE_TEST_ASSERT(kTest, vigil.context().is_compiled());

        uint64_t const head = vigil.ring_total_produced();
        for (uint32_t i = K; i < NUM_OPS; ++i) {
            DispatchResult const result = dispatch_built(vigil, make_op(3, i));
            CRUCIBLE_TEST_ASSERT(kTest,
                                 result.is_compiled() && crucible::test::compiled_op_index_of(result) == OpIndex{i});
        }
        for (uint32_t i = 0; i < NUM_OPS; ++i) {
            OpData const data = make_op(4, i);
            DispatchResult const result =
                i % 2 == 0 ? dispatch_built(vigil, data)
                           : crucible::test::dispatch_synthetic(vigil, data.entry, data.metas, data.n_metas);
            CRUCIBLE_TEST_ASSERT(kTest,
                                 result.is_compiled() && crucible::test::compiled_op_index_of(result) == OpIndex{i});
        }
        CRUCIBLE_TEST_ASSERT(kTest, vigil.ring_total_produced() == head);

        // An op that the region does not hold diverges, and the cold path
        // gives the answer of dispatch_op.
        OpData diverged = make_op(5, 0);
        diverged.entry.schema_hash = SchemaHash{0x9999};
        DispatchResult const result = dispatch_built(vigil, diverged);
        CRUCIBLE_TEST_ASSERT(kTest, result.is_record() && result.status() == ReplayStatus::DIVERGED);
        CRUCIBLE_TEST_ASSERT(kTest, vigil.diverged_count() == 1);
    }

    ::fixy::check::pass(kTest, "  test_dispatch_built_matches_dispatch_op: PASSED\n");
}

}  // namespace test_vigil_dispatch
