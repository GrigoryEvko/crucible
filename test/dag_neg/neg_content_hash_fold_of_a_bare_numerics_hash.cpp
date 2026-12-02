// Negative-compile test.  This file must fail to compile.
//
// A fold of a content hash takes the hash of the numerics of a run that
// compute_numerics_hash gives.  A bare NumericsHash can hold zero, the hash of
// no policy, or the end-of-region marker.  The fold door takes no bare hash,
// so such a value does not reach it.
//
// Companion: neg_content_hash_fold_of_an_unhashed_recipe.cpp refuses a recipe
// that no door hashed.

#include <crucible/MerkleDag.h>

int main() {
    const ::fixy::View<const crucible::TraceEntry> ops{};
    static_cast<void>(crucible::compute_content_hash(ops, crucible::NumericsHash{}));
    return 0;
}
