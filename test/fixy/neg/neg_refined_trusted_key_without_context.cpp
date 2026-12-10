// The test door of the key of the trusted mints takes a context that owns
// Test.  A call with no context does not compile: only a grant of a door that
// holds the predicate by its construction makes the key without a test
// context.

#include <fixy/Refined.h>

int main() {
    [[maybe_unused]] auto refused = fixy::mint_trusted_refinement_key();
    return 0;
}
