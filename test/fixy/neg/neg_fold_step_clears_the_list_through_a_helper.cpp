// Negative-compile test. This file must fail to compile.
//
// The step of the fold gives the list to a function that clears it.  The fold walks a
// View of the same list, so the Boxes end, and the step and each later step read them.
//
// Expected diagnostic: the fold reads a borrow of the list after the step ends the Boxes.

#include <fixy/Core.h>
#include <foundation/core/Walk.h>

namespace {

using Boxes = ::fixy::FixedList<::fixy::Box<int>, 4>;

void drop_all(Boxes& boxes) noexcept { boxes.clear(); }

[[maybe_unused]] int sum_a_cleared_list(Boxes& boxes) noexcept {
    return boxes.view().walk().fold(0, [&boxes](int total, ::fixy::Box<int> const& box) noexcept {
        drop_all(boxes);
        return total + *box;
    });
}

}  // namespace

int main() { return 0; }
