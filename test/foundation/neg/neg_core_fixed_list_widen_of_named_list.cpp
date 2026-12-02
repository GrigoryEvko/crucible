// widen_list takes the list by move, as map_list does, and ends it.  A named
// list does not bind, and the caller moves it into the door.

#include <foundation/core/List.h>

int main() {
    ::foundation::core::FixedList<int, 2> list{};
    static_cast<void>(list.append(1).expect("the list has room"));
    auto const wide = ::foundation::core::widen_list<4>(list);
    return static_cast<int>(wide.size());
}
