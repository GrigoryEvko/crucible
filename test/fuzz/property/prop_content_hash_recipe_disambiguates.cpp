// ═══════════════════════════════════════════════════════════════════
// prop_content_hash_recipe_disambiguates — integration test at scale
// of the recipe fold in compute_content_hash.
//
// Property: for any random ops sequence and two semantically distinct
// recipes A, B:
//
//   compute_content_hash(ops, A) != compute_content_hash(ops, B)
//   compute_content_hash(ops) != compute_content_hash(ops, A)
//
// This is THE load-bearing safety property of the recipe fold:
// KernelCache lookups must NOT collide across recipes.
// A regression here silently breaks replay determinism.
//
// Catches:
//   - Future refactor that drops the recipe fold from
//     compute_content_hash (callers would silently lose the
//     disambiguation; KernelCache would serve cross-recipe kernels)
//   - Hash-fold ordering bugs that make the recipe contribution
//     XOR-cancel against ops contribution at edge inputs
//
// Strategy: per iteration, generate (ops, recipe_a, recipe_b) where
// recipe_a and recipe_b are semantically distinct.  Verify the three
// content_hash inequalities.  100K iterations exhaustively sample
// the (ops, recipe_a, recipe_b) cross-product space.
// ═══════════════════════════════════════════════════════════════════

#include "property_runner.h"
#include "random_input.h"

#include <crucible/MerkleDag.h>
#include <crucible/NumericalRecipe.h>

int crucible::fuzz::prop::run_property(::fixy::os::Args const arguments) {
    using namespace crucible;
    using namespace crucible::fuzz::prop;
    const Config cfg = parse_args(arguments);
    // The most ops of a triple.
    static constexpr unsigned MAX = 8;

    return run(
        "compute_content_hash recipe disambiguation", cfg,
        [](Rng& rng) {
            // The schema hash of each op.  An op does not copy, so the triple
            // holds the hashes, and the property builds the ops.
            struct Triple {
                ::foundation::core::FixedArray<SchemaHash, MAX> schemas;
                uint8_t count;
                NumericalRecipe recipe_a;
                NumericalRecipe recipe_b;
            };
            Triple t{};
            t.count = static_cast<uint8_t>(rng.next_below(MAX) + 1);
            for (uint8_t i = 0; i < t.count; ++i) {
                t.schemas.set(::fixy::Index<MAX>::check(i).expect("the count is at most MAX"),
                              SchemaHash{rng.next64()});
            }
            t.recipe_a = hashed(random_recipe(rng));
            // Generate recipe_b until it semantically differs from
            // recipe_a (with random inputs, this almost always passes
            // on the first try; the loop is defensive).
            do {
                t.recipe_b = hashed(random_recipe(rng));
            } while (t.recipe_b.hash == t.recipe_a.hash);
            return t;
        },
        [](const auto& t) {
            // One frame on an arena of the check builds the ops.
            ::fixy::BumpArena<DagArena> arena =
                ::fixy::mint_bump_arena<DagArena>(::fixy::Quantity<::fixy::unit::Byte, std::size_t>{4096});
            const ::fixy::ArenaRun<TraceEntry const, DagArena> ops =
                ::foundation::core::with_arena_frame(arena, [&t](auto& frame) noexcept {
                    auto made = make_op_run(::foundation::effects::testing::test().alloc, frame, t.count);
                    for (uint8_t i = 0; i < t.count; ++i) {
                        hold_op(made, i)->schema_hash = *t.schemas.view().get(i).expect("the count is at most MAX");
                    }
                    const auto& built = made;
                    return built.weaken();
                });
            const ::fixy::View<const TraceEntry> ops_span = ops.view();

            const auto h_none = compute_content_hash(ops_span);
            const auto h_a = compute_content_hash(ops_span, compute_recipe_hash(t.recipe_a));
            const auto h_b = compute_content_hash(ops_span, compute_recipe_hash(t.recipe_b));

            // Three pairwise inequalities — the cross-recipe-cache-
            // collision-prevention contract.
            if (h_a == h_b) return false;
            if (h_a == h_none) return false;
            if (h_b == h_none) return false;
            return true;
        });
}
