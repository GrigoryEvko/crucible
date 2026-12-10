// The test door of the key of an OpaqueLifetime band takes a context that owns
// Test.  A call with no context does not compile, and no other door makes the
// key.

#include <fixy/Bands.h>

int main() {
    [[maybe_unused]] auto refused = fixy::mint_opaque_lifetime_key();
    return 0;
}
