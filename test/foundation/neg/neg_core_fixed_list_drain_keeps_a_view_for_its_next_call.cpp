// The body of a drain of a FixedList takes each element by reference.  It is an rvalue
// that holds a View by value, and its call is not const.  The drain calls it for each
// element, so a call can store a View of its element in the body, and the next call
// reads it after the end of that element.  The drain refuses it (LentArmStoresNoBorrow
// of foundation/core/Choice.h).

#include <foundation/core/List.h>
#include <foundation/core/Region.h>

#include <cstdint>
#include <utility>

int main() {
    ::foundation::core::FixedList<std::uint64_t, 4> list{};
    std::move(list).drain(
        [kept = ::foundation::core::View<int const>{}](std::uint64_t const& element) mutable noexcept {
            static_cast<void>(element);
            kept = ::foundation::core::View<int const>{};
        });
    return 0;
}
