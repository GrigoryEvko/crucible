// widen_list gives a list of a capacity at least the capacity of the list.
// A list of a smaller capacity can hold fewer elements than the list, so the
// door refuses it at compile time, with no run-time check of the count.

#include <foundation/core/List.h>

int main() {
    ::foundation::core::FixedList<int, 4> list{};
    static_cast<void>(list.append(1).expect("the list has room"));
    auto const narrow = ::foundation::core::widen_list<2>(static_cast<::foundation::core::FixedList<int, 4>&&>(list));
    return static_cast<int>(narrow.size());
}
