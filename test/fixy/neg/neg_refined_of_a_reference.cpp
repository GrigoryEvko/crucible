// A refinement holds a value of its own and no reference.
//
// Violation: the mint takes a const reference, so the count changes after the
// check, and the refinement still states that it is positive.
//
// Expected diagnostic: the assertion of the class gives the reason.

#include <fixy/Predicates.h>
#include <fixy/Refined.h>

int main() {
    int count = 5;
    auto const held = ::fixy::mint_refined<::fixy::positive, int const&>(count);
    count = -7;
    return held.value() < 0 ? 1 : 0;
}
