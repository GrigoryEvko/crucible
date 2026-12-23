// Negative-compile test. This file must fail to compile.
//
// The filter walks a View of the list, and its closure clears the list.  So the Boxes
// end, and the closure and each later step of the walk read them.
//
// Expected diagnostic: the filter reads a borrow of the list after the closure ends the
// Boxes.

#include <fixy/Core.h>
#include <foundation/core/Walk.h>

namespace {

using Boxes = ::fixy::FixedList<::fixy::Box<int>, 4>;

[[maybe_unused]] std::size_t count_a_cleared_list(Boxes& boxes) noexcept {
    return boxes.view()
        .walk()
        .filter([&boxes](::fixy::Box<int> const& box) noexcept {
            boxes.clear();
            return *box == 8;
        })
        .count();
}

}  // namespace

int main() { return 0; }
