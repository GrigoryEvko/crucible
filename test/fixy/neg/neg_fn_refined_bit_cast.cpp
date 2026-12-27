// Negative-compile test.  This file must fail to compile.
//
// Violation: bit_cast of an int into a binding that states a predicate.
//
// The mint of a refined pack takes a Refined of its predicate, so a check ran
// on the value.  The bytes of -5 hold no such proof.  The annotation of the
// binding refuses the bit copy of the base, so no binding says "positive" and
// holds -5.

#include <fixy/Core.h>
#include <fixy/Fn.h>

int main() {
    auto forged = ::fixy::bit_cast<::fixy::fn<int, ::fixy::atom::refined_with<::fixy::IsPositive>>>(-5);
    return std::move(forged).value();
}
