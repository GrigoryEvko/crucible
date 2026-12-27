// Negative-compile test.  This file must fail to compile.
//
// Violation: bit_cast of an int into a binding that states a predicate and the
// grade atom::copy.
//
// A binding that copies refuses bytes too.  A copy of a real binding keeps the
// fact that a check proved, and the bytes of -5 hold no such fact.

#include <fixy/Core.h>
#include <fixy/Fn.h>

int main() {
    auto const forged =
        ::fixy::bit_cast<::fixy::fn<int, ::fixy::atom::refined_with<::fixy::IsPositive>, ::fixy::atom::copy>>(-5);
    return forged.value();
}
