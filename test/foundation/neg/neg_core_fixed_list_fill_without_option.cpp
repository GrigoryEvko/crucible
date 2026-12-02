// fill_list takes a function that gives an Option for each position of the
// list, so a position with no element gives none.  A function that gives a
// plain value for each position does not compile.

#include <foundation/core/List.h>

int main() {
    auto const list = ::foundation::core::fill_list<4>(
        [](::foundation::core::Index<4> position) noexcept { return static_cast<int>(position.raw()); });
    return static_cast<int>(list.size());
}
