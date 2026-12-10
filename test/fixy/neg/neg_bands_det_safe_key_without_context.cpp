// The test door of the key of a DetSafe band takes a context that owns Test.
// A call with no context does not compile: only a grant of a door that
// computes the value makes the key without a test context.

#include <fixy/Bands.h>

int main() {
    [[maybe_unused]] auto refused = fixy::mint_det_safe_key();
    return 0;
}
