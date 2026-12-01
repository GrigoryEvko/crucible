#include <crucible/forge/recipes/Network.h>

// Constraints under the public source tag are not constraints of a recipe.
// The tag of declared constraints is keyed, so only query_constraints gives
// them, and a copy of the old mint_tagged call does not compile.  The
// constraints of the copy admit lossy compression with byte-identical
// results, which no recipe gives.

int main() {
    namespace net = crucible::forge::recipes;

    net::DeclaredNetworkRecipeConstraints const constraints =
        ::fixy::mint_tagged<::fixy::tags::source::NetworkRecipeRegistry>(net::NetworkRecipeConstraints{
            .lossy_compression_allowed = true,
            .equivalence = net::NetworkEquivalenceClass::ByteIdentical,
        });
    (void)constraints;
    return 0;
}
