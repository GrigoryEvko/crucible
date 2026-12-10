// The test door of the key of an AllocClass band takes a context that owns
// Test.  A call with no context does not compile: only a grant of a door whose
// allocator holds the claim makes the key without a test context.

#include <fixy/Bands.h>

int main() {
    [[maybe_unused]] auto refused = fixy::mint_alloc_class_key();
    return 0;
}
