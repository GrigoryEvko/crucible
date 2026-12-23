// Negative-compile test. This file must fail to compile.
//
// The callee gets a View of an array in a Box, and a Ref of the Box.  It puts a new Box in
// the place of the old one through the Ref, so the array ends, and then it reads the View.
// The View and the Ref can both write the Box, but the Ref names the whole Box.
//
// Expected diagnostic: the call reads a borrow of the Box after the callee ends it.

#include <fixy/Core.h>

#include <utility>

namespace {

struct Row {
    ::fixy::FixedArray<int, 4> numbers{};
};
using Owner = ::fixy::Box<Row>;

template <class Brand>
int replace_then_read(::fixy::View<int const> view, ::fixy::Ref<Owner, Brand> owner, Owner&& next) noexcept {
    *owner = std::move(next);
    int total = 0;
    for (int const number : view)
        total += number;
    return total;
}

[[maybe_unused]] int read_the_old_row(Owner& owner, Owner next) noexcept {
    return replace_then_read(owner->numbers.view(), ::fixy::to(owner), std::move(next));
}

}  // namespace

int main() { return 0; }
