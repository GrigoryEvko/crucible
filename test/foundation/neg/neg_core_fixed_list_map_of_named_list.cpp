// map_list takes the list by move, so the function reaches no element of it
// through a different name.  A named list does not bind, and the caller moves
// it into the door.

#include <foundation/core/List.h>

int main() {
    ::foundation::core::FixedList<int, 4> list;
    static_cast<void>(list.append(1).expect("the list has room"));
    auto const doubled = ::foundation::core::map_list(list, [](int value) noexcept { return value * 2; });
    return static_cast<int>(doubled.size());
}
