// The marks of the front end go to the next op that reaches the Vigil, one
// time.  A step mark and a forward mark before one op give that op both
// marks, a second mark of a kind changes nothing, and the op after it takes
// no mark.

#include <crucible/TraceRing.h>
#include <crucible/Types.h>
#include <crucible/Vigil.h>
#include <fixy/Core.h>

#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <foundation/effects/Effect.h>
#include "vigil_harness.h"

namespace {

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

using crucible::EntryMarks;
using crucible::TraceRing;
using crucible::Vigil;

void test_marks_go_to_the_next_op_once() {
    Vigil vigil = crucible::mint_vigil(::fixy::InitLoadCtx{::foundation::effects::testing::init()}, {});
    TraceRing::Entry entry{};
    entry.schema_hash = crucible::SchemaHash{0x71};
    entry.shape_hash = crucible::ShapeHash{0x72};
    entry.num_inputs = 1;
    entry.num_outputs = 1;
    const ::fixy::FixedArray<crucible::TensorMeta, 2> metas{};
    // The record claims the Vigil for this thread, the producer thread.
    CRUCIBLE_TEST_ASSERT(kTest, crucible::test::record_synthetic(vigil, entry, metas, 2));
    const crucible::VigilFgCtx fg = vigil.mint_producer_context();

    CRUCIBLE_TEST_ASSERT(kTest, vigil.take_entry_marks(fg) == ::fixy::some(EntryMarks::none));
    vigil.mark_iteration_entry(fg);
    CRUCIBLE_TEST_ASSERT(kTest, vigil.take_entry_marks(fg) == ::fixy::some(EntryMarks::iteration));
    CRUCIBLE_TEST_ASSERT(kTest, vigil.take_entry_marks(fg) == ::fixy::some(EntryMarks::none));

    vigil.mark_iteration_entry(fg);
    vigil.mark_forward_entry(fg, crucible::IterationDetector::ModelNumber{0});
    vigil.mark_iteration_entry(fg);
    CRUCIBLE_TEST_ASSERT(kTest, vigil.take_entry_marks(fg) == ::fixy::some(EntryMarks::forward_and_iteration));
    CRUCIBLE_TEST_ASSERT(kTest, vigil.take_entry_marks(fg) == ::fixy::some(EntryMarks::none));
    ::fixy::check::pass(kTest, "  test_marks_go_to_the_next_op_once: PASSED\n");
}

}  // namespace

int main() {
    test_marks_go_to_the_next_op_once();
    ::fixy::check::pass(kTest, "test_vigil_entry_marks: 1 group, all passed\n");
    return 0;
}
