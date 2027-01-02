// Eight threads that have blocks of each size, and that give some of them to each other (the programs of
// large_block_programs.h).  They take blocks as threads of three nodes, with a zero in each byte or with old bytes, through
// the heap door and from the spaces.  Some blocks are small, so the pages of free large blocks go to chunks.  Two of the
// threads fork again and again.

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

// The blocks that one of the eight threads holds, and its steps before a fork and after it.
constexpr std::uint32_t kLive = ::crucible::test::kIsUnderThreadSanitizer ? 3 : 10;
constexpr std::size_t kSteps = ::crucible::test::kIsUnderThreadSanitizer ? 60 : 200;
// The forks of a thread that forks.
constexpr std::size_t kForks = 3;

}  // namespace

int crucible::test::run_properties(::fixy::TestRunnerCtx const& test, ::fixy::check::PropertyPlan const& plan) {
    // The program has a purger of its own, and the spaces take one.
    ::fixy::pages::set_memory_helper(large::context_of_threads(), ::fixy::pages::MemoryHelper::off);
    ::fixy::check::property(test, plan, "each thread finds the bytes of its large blocks", ::fixy::check::RunCount{2},
                            [&test](::fixy::check::Draw& draw) noexcept {
                                Load const load{large::Sizes::each, kLive, kSteps};
                                large::run_process(test, [&test, load, seed = draw.word()]() noexcept {
                                    large::run_threads(
                                        test, 8, large::Churner{seed, load, kForks},
                                        large::Churner{seed + 1, load, kForks}, large::Churner{seed + 2, load, 0},
                                        large::Churner{seed + 3, load, 0}, large::Churner{seed + 4, load, 0},
                                        large::Churner{seed + 5, load, 0}, large::Churner{seed + 6, load, 0},
                                        large::Churner{seed + 7, load, 0}, large::BusyPurger{});
                                });
                                return true;
                            });
    ::fixy::check::pass(test, "test_alloc_large_crowd: PASSED\n");
    return 0;
}
