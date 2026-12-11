// The roster of the stable numbers of the session registry
// (fixy/session/ShapeNumbers.h): each shape and each note of each family of
// fixy/session has a row, each number is in the block of
// combinator_number_base, and no two rows share a number.  The registry is
// closed by the seals of its families, so a new shape fails here until it
// takes a row.  The unit includes each family of the registry.

#include <fixy/check/Check.h>
#include <fixy/Ctx.h>
#include <fixy/session/Recording.h>
#include <fixy/session/Replay.h>
#include <fixy/session/ShapeNumbers.h>
#include <fixy/session/Subtype.h>
#include <fixy/session/VersionedSession.h>

namespace test_session_combinator_numbers_types {
struct Unit {};
}  // namespace test_session_combinator_numbers_types

static_assert(::fixy::session::has_a_row_for_each_shape<test_session_combinator_numbers_types::Unit>());
static_assert(::fixy::session::is_shape_roster_distinct());

int main() {
    ::fixy::check::pass(::fixy::TestRunnerCtx{::foundation::effects::testing::test()},
                        "test_session_combinator_numbers: OK\n");
    return 0;
}
