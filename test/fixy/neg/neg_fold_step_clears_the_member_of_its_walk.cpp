// Negative-compile test. This file must fail to compile.
//
// The list that the fold walks is a member of a class.  The step captures the object of
// the class and clears the member, so the Boxes end, and each later step reads them.
//
// Expected diagnostic: the fold reads a borrow of the member after the step ends the
// Boxes.

#include <fixy/Core.h>
#include <foundation/core/Walk.h>

namespace {

struct Shelf {
    ::fixy::FixedList<::fixy::Box<int>, 4> boxes{};
};

[[maybe_unused]] int sum_a_cleared_member(Shelf& shelf) noexcept {
    return shelf.boxes.view().walk().fold(0, [&shelf](int total, ::fixy::Box<int> const& box) noexcept {
        shelf.boxes.clear();
        return total + *box;
    });
}

}  // namespace

int main() { return 0; }
