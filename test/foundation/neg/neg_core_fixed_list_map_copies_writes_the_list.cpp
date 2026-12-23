// Negative-compile test.  This file must fail to compile.
//
// map_list_copies reads the count of the list one time.  A function that reaches the
// same list for a write could take its elements out during the map, so the door does
// not take it.
//
// Expected diagnostic: the overload of a function that reaches a writer, with its
// reason.

#include <foundation/core/List.h>

int main() {
    ::foundation::core::FixedList<int, 4> list;
    static_cast<void>(list.append(1).expect("the list has room"));
    auto const doubled = ::foundation::core::map_list_copies(list, [&list](int value) noexcept {
        list.clear();
        return value * 2;
    });
    return static_cast<int>(doubled.size());
}
