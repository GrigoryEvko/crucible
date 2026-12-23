// Negative-compile test. This file must fail to compile.
//
// The step of the fold is a closure with a name.  The closure clears the list that the
// fold walks, so the Boxes end, and the step and each later step read them.
//
// Expected diagnostic: the fold reads a borrow of the list after the step ends the Boxes.

#include <fixy/Core.h>
#include <foundation/core/Walk.h>

namespace {

using Boxes = ::fixy::FixedList<::fixy::Box<int>, 4>;

[[maybe_unused]] int sum_a_cleared_list(Boxes& boxes) noexcept {
    auto const step = [&boxes](int total, ::fixy::Box<int> const& box) noexcept {
        boxes.clear();
        return total + *box;
    };
    return boxes.view().walk().fold(0, step);
}

}  // namespace

int main() { return 0; }
