// The key of an AllocClass band has a private constructor: only a grant of a
// door whose allocator holds the claim, and the test door, make one.  A key
// that a caller builds itself does not compile.

#include <fixy/Bands.h>

int main() {
    [[maybe_unused]] fixy::AllocClassKey forged{};
    return 0;
}
