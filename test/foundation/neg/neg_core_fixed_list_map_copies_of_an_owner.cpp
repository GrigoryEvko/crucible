// Negative-compile test.  This file must fail to compile.
//
// map_list_copies gives the function a copy of each element, and the list keeps the
// element.  A Box is the one owner of its object, so it has no copy, and the door
// does not take a list of boxes.
//
// Expected diagnostic: the overload of an element with no copy, with its reason.

#include <foundation/core/List.h>
#include <foundation/core/Ref.h>

int main() {
    ::foundation::core::FixedList<::foundation::core::Box<int>, 4> const boxes{};
    auto const ones =
        ::foundation::core::map_list_copies(boxes, [](::foundation::core::Box<int>) noexcept { return 1; });
    return static_cast<int>(ones.size());
}
