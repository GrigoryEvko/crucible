// The start of the record path loads the host facts of
// fixy/concurrent/ParallelismRule.h.  The pipeline of a Vigil reads them for
// its dispatch, and a process that never loads them dispatches on the
// fallback facts with no sign of it.  So a Vigil start that loads no facts
// fails here, and not as a quiet slow run.

#include <crucible/Vigil.h>
#include <fixy/Core.h>
#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/concurrent/ParallelismRule.h>
#include <foundation/effects/Effect.h>

namespace {

// The context of the test, which each check of the Check family takes.
constexpr ::fixy::TestRunnerCtx kTest{::foundation::effects::testing::test()};

// No code of this process loads the facts before the Vigil, and the start
// of the Vigil loads them.
void test_the_start_of_a_vigil_loads_the_host_facts() {
    constexpr ::foundation::effects::cap::Nondet kFactsRead = ::foundation::effects::testing::test().nondet;
    CRUCIBLE_TEST_ASSERT(kTest, !::fixy::concurrent::ParallelismRule::are_host_facts_loaded(kFactsRead));
    crucible::Vigil const vigil = crucible::mint_vigil(::fixy::InitLoadCtx{::foundation::effects::testing::init()}, {});
    static_cast<void>(vigil);
    CRUCIBLE_TEST_ASSERT(kTest, ::fixy::concurrent::ParallelismRule::are_host_facts_loaded(kFactsRead));
    ::fixy::check::pass(kTest, "  the start of a Vigil loads the host facts: PASSED\n");
}

}  // namespace

int main() {
    test_the_start_of_a_vigil_loads_the_host_facts();
    return 0;
}
