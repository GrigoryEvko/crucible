// The key of the trusted mints has a private constructor: only a grant of a
// door that holds the predicate by its construction, and the test door, make
// one.  A key that a caller builds itself does not compile.

#include <fixy/Refined.h>

int main() {
    [[maybe_unused]] fixy::TrustedRefinementKey forged{};
    return 0;
}
