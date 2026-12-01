#include <crucible/forge/recipes/Network.h>

// The key of the tag of declared constraints has a private constructor, and
// its one friend is the door of query_constraints.  A file that writes the key
// at the keyed retag does not compile, so no file tags constraints that no
// recipe gives.

int main() {
    namespace net = crucible::forge::recipes;

    net::DeclaredNetworkRecipeConstraints const constraints = ::fixy::retag<net::declared::NetworkRecipe>(
        ::fixy::mint_tagged<::fixy::tags::source::NetworkRecipeRegistry>(net::NetworkRecipeConstraints{}),
        net::detail::NetworkRecipeKey{});
    (void)constraints;
    return 0;
}
