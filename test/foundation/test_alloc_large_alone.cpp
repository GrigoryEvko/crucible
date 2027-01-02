// One thread that takes and gives large blocks whose counts share a list, with small blocks between them (the programs of
// large_block_programs.h).  The cases of a known order are in test_alloc_large_space.cpp and test_alloc_large_blocks.cpp.

#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/check/Property.h>
#include <fixy/os/MemoryHelper.h>

#include "../under_thread_sanitizer.h"
#include "large_block_programs.h"
#include "property_main.h"

#include <cstddef>

namespace large = ::crucible::test::large_blocks;
using large::Load;

namespace {

// The steps of the thread.
constexpr std::size_t kSteps = ::crucible::test::kIsUnderThreadSanitizer ? 200 : 400;

}  // namespace

int crucible::test::run_properties(::fixy::TestRunnerCtx const& test, ::fixy::check::PropertyPlan const& plan) {
    // The program has a purger of its own, and the spaces take one.
    ::fixy::pages::set_memory_helper(large::context_of_threads(), ::fixy::pages::MemoryHelper::off);
    ::fixy::check::property(test, plan, "one thread finds the bytes of its large blocks", ::fixy::check::RunCount{8},
                            [&test](::fixy::check::Draw& draw) noexcept {
                                Load const load{large::Sizes::of_one_list, 8, kSteps};
                                large::run_process(test, [&test, load, seed = draw.word()]() noexcept {
                                    large::run_threads(test, 0, large::ThreadAlone{seed, load});
                                });
                                return true;
                            });
    ::fixy::check::pass(test, "test_alloc_large_alone: PASSED\n");
    return 0;
}
