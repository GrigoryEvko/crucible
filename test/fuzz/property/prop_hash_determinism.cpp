// ═══════════════════════════════════════════════════════════════════
// prop_hash_determinism — same input → same hash, N trials.
//
// Catches:
//   - Static-local / process-global state in hash functions
//   - Compiler-introduced non-determinism (uninit reads, random
//     padding, etc.)
//   - ASLR-derived entropy leaking into Family-A hashes (a Family-A
//     hash that varies across calls would silently break Cipher
//     load-path identity)
//
// Strategy: for each iteration, generate a random input, hash it
// 8 times in a row, assert all 8 hashes match.  Multiple calls in
// the same iteration ensure no in-process drift; running across
// many iterations covers the input space.
// ═══════════════════════════════════════════════════════════════════

#include "property_main.h"
#include "random_input.h"

#include <crucible/MerkleDag.h>
#include <crucible/NumericalRecipe.h>

int crucible::test::run_properties(::fixy::TestRunnerCtx const& test, ::fixy::check::PropertyPlan const& plan) {
    using namespace crucible;
    using namespace crucible::fuzz::prop;

    holds_on_each(
        test, plan, "compute_recipe_hash determinism", RunCount{1000},
        [](Draw& draw) noexcept { return random_recipe(draw); },
        [](const NumericalRecipe& r) {
            const auto h0 = compute_recipe_hash(r);
            for (int k = 0; k < 8; ++k) {
                if (compute_recipe_hash(r) != h0) return false;
            }
            return true;
        });
    return 0;
}
