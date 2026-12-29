// The predicate of find_if is a union that holds a View, and its call is not const.  A
// union can have a call operator, so it is a body as a class is.  The scan calls it for
// each element, so a call can store a View of its own local in the union, and the next
// call reads it.  The scan refuses it (RepeatGates of foundation/core/DoorGates.h).

#include <foundation/core/Algorithms.h>
#include <foundation/core/Array.h>
#include <foundation/core/Region.h>

union KeepsAView {
    int number;
    ::foundation::core::View<int const> kept;

    constexpr KeepsAView() noexcept : kept{} {}
    bool operator()(int const& value) noexcept {
        kept = ::foundation::core::View<int const>{};
        return kept.size() == 0 && value == 2;
    }
};

int main() {
    ::foundation::core::FixedArray<int, 3> const values{1, 2, 3};
    auto const found = ::foundation::core::find_if(values.view(), KeepsAView{});
    return static_cast<int>(found.is_some());
}
