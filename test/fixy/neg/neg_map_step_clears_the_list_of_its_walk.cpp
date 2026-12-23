// Negative-compile test. This file must fail to compile.
//
// The map walks a View of the list, and its closure clears the list.  So the Boxes end,
// and the closure and each later step of the walk read them.
//
// Expected diagnostic: the map reads a borrow of the list after the closure ends the
// Boxes.

#include <fixy/Core.h>
#include <foundation/core/Walk.h>

#include <utility>

namespace {

using Boxes = ::fixy::FixedList<::fixy::Box<int>, 4>;

[[maybe_unused]] int sum_a_cleared_list(Boxes& boxes) noexcept {
    auto walk = boxes.view().walk().map([&boxes](::fixy::Box<int> const& box) noexcept {
        boxes.clear();
        return *box;
    });
    return std::move(walk).fold(0, [](int total, int number) noexcept { return total + number; });
}

}  // namespace

int main() { return 0; }
