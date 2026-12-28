// The element that build_at makes borrows no part of an argument that the caller moves
// into the door.
//
// Violation: the element is a View, and the argument is a temporary with an array.  The
// function gives a View of that array through a second name of the argument, so the
// element would name an array that ends with the call.
//
// Expected diagnostic: the result twin of the door tells that the argument ends with the
// call.

#include <foundation/core/Array.h>
#include <foundation/core/Region.h>

namespace {
using IntView = ::foundation::core::View<int const>;

struct Holder {
    IntView note{};
    ::foundation::core::FixedArray<int, 4> own{7, 7, 7, 7};
};
}  // namespace

int main() {
    ::foundation::core::FixedArray<IntView, 2> kept{};
    kept.build_at(
        ::foundation::core::index<0>(),
        [](Holder&& other) noexcept -> IntView {
            Holder& second = other;
            return second.own.view();
        },
        Holder{});
    return static_cast<int>(kept.size());
}
