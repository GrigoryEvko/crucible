// The key of the trusted mints has a private constructor, and only its door
// mint_trusted_refinement_key makes one.  A key that a caller builds itself
// does not compile.

#include <fixy/Refined.h>

int main() {
    [[maybe_unused]] decltype(fixy::mint_trusted_refinement_key()) forged{};
    return 0;
}
