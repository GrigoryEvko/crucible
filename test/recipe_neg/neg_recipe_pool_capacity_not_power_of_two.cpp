// Negative-compile test. This file must fail to compile.
//
// RecipePool::capacity_ is a RecipePool::Capacity, a fixy::PowerOfTwo of
// the domain RecipeCapacityTag.  The probe masks with the capacity minus
// one, so the constructor of the type refuses a constant that is not a
// power of two.
//
// Expected diagnostic: the consteval constructor of PowerOfTwo calls a
// function that is not constexpr for the constant 12.

#include <crucible/RecipePool.h>

#include <cstdint>

int main() {
    constexpr crucible::RecipePool::Capacity bad{std::uint32_t{12}};
    (void)bad;
}
