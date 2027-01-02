// Two threads that have many blocks of 2.1 to 2.5 MiB beside the purge (the programs of large_block_programs.h).  So a step
// of the purge can stop at the end of a space, and the next block then stands there.

#include <fixy/Ctx.h>
#include <fixy/check/Check.h>
#include <fixy/check/Property.h>
#include <fixy/os/MemoryHelper.h>

#include "../under_thread_sanitizer.h"
#include "large_block_programs.h"
#include "property_main.h"

#include <cstddef>
#include <cstdint>

namespace large = ::crucible::test::large_blocks;
using large::Load;

namespace {

// The blocks that one of the two threads holds, and its steps.
constexpr std::uint32_t kLive = ::crucible::test::kIsUnderThreadSanitizer ? 24 : 48;
constexpr std::size_t kSteps = ::crucible::test::kIsUnderThreadSanitizer ? 600 : 2000;

}  // namespace

int crucible::test::run_properties(::fixy::TestRunnerCtx const& test, ::fixy::check::PropertyPlan const& plan) {
    // The program has a purger of its own, and the spaces take one.
    ::fixy::pages::set_memory_helper(large::context_of_threads(), ::fixy::pages::MemoryHelper::off);
    ::fixy::check::property(test, plan, "the purge ends beside two threads", ::fixy::check::RunCount{4},
                            [&test](::fixy::check::Draw& draw) noexcept {
                                Load const load{large::Sizes::some_granules, kLive, kSteps};
                                large::run_process(test, [&test, load, seed = draw.word()]() noexcept {
                                    large::run_threads(test, 2, large::Churner{seed, load, 0},
                                                       large::Churner{seed + 1, load, 0}, large::BusyPurger{});
                                });
                                return true;
                            });
    ::fixy::check::pass(test, "test_alloc_large_pair: PASSED\n");
    return 0;
}
