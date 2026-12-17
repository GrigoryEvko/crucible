// The test door of the key of a PageBacking band takes a context that owns
// Test.  A call with no context does not compile.

#include <fixy/Bands.h>

int main() {
    [[maybe_unused]] auto refused = fixy::mint_page_backing_key();
    return 0;
}
