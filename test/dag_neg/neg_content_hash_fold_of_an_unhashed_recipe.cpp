// Negative-compile test.  This file must fail to compile.
//
// A fold of a content hash takes the hash of a recipe that
// compute_recipe_hash gives.  A recipe that no door hashed holds the hash
// zero, the hash of no recipe, so its fold would give the hash of a region
// with no recipe.  The fold door takes no recipe, so the recipe does not
// reach it.
//
// Companion: neg_content_hash_fold_of_a_bare_numerics_hash.cpp refuses a bare
// hash of the numerics of a run.

#include <crucible/MerkleDag.h>

int main() {
    const crucible::NumericalRecipe recipe{};
    const ::fixy::View<const crucible::TraceEntry> ops{};
    static_cast<void>(crucible::compute_content_hash(ops, recipe));
    return 0;
}
