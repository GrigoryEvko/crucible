// Negative-compile test. This file must fail to compile.
//
// take_last() ends the last element of the list, and the older View still counts it.
// No storage ends, so the read gives an old value and no tool of the run time stops it.
//
// Expected diagnostic: the read uses a borrow of the list after the call of take_last().

#include <fixy/Core.h>

namespace {

using Numbers = ::fixy::FixedList<int, 4>;

[[maybe_unused]] int read_after_the_last_number_left(Numbers& numbers) noexcept {
    ::fixy::View<int const> const view = numbers.view();
    static_cast<void>(numbers.take_last());
    int total = 0;
    for (int const number : view)
        total += number;
    return total;
}

}  // namespace

int main() { return 0; }
