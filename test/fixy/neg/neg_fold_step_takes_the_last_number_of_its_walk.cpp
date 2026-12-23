// Negative-compile test. This file must fail to compile.
//
// The fold walks a View of the list, and its step takes the last number out of the list.
// No storage ends, but the View still counts the numbers that left.  So the fold adds old
// numbers, and no tool of the run time stops it.
//
// Expected diagnostic: the fold reads a borrow of the list after the step takes a number.

#include <fixy/Core.h>
#include <foundation/core/Walk.h>

namespace {

using Numbers = ::fixy::FixedList<int, 4>;

[[maybe_unused]] int sum_the_numbers_that_left(Numbers& numbers) noexcept {
    return numbers.view().walk().fold(0, [&numbers](int total, int const& number) noexcept {
        static_cast<void>(numbers.take_last());
        return total + number;
    });
}

}  // namespace

int main() { return 0; }
