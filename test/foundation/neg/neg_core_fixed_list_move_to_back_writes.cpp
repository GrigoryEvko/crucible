// move_to_back_if gives a Ref of a const element.  A Ref copies, so a Ref
// that writes would be a second writer of the element, and a write through
// the Ref does not compile.

#include <foundation/core/List.h>

int main() {
    ::foundation::core::FixedList<int, 4> list;
    static_cast<void>(list.append(1).expect("the list has room"));
    auto const moved = list.move_to_back_if([](int const& element) noexcept { return element == 1; });
    *moved.expect("the list holds 1") = 2;
    return 0;
}
