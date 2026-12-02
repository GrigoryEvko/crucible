// try_map_list takes a function that gives a Result, whose error stops the
// map.  A function that gives a plain value is the function of map_list, so
// try_map_list refuses it.

#include <foundation/core/List.h>

int main() {
    ::foundation::core::FixedList<int, 4> list;
    static_cast<void>(list.append(1).expect("the list has room"));
    auto const doubled = ::foundation::core::try_map_list(static_cast<::foundation::core::FixedList<int, 4>&&>(list),
                                                          [](int value) noexcept { return value * 2; });
    return static_cast<int>(doubled.is_ok());
}
