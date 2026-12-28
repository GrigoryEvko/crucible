// A sealed refinement holds a value of its own and no reference.
//
// Violation: the mint takes a const reference to a temporary number, which ends
// at the end of the full expression.
//
// Expected diagnostic: the assertion of the class gives the reason.

#include <fixy/Predicates.h>
#include <fixy/Refined.h>

int main() {
    auto const held = ::fixy::mint_sealed_refined<::fixy::positive, int const&>(5);
    return held.value();
}
