// The key function of find_lower_bound_by_key is an rvalue that holds a View by value,
// and its call is not const.  The search calls it for each step, so a call can store a
// View of its own local in the function, and the next call reads it.  The search
// refuses it (RepeatGates of foundation/core/DoorGates.h).

#include <foundation/core/Algorithms.h>
#include <foundation/core/Array.h>
#include <foundation/core/Region.h>

int main() {
    ::foundation::core::FixedArray<int, 3> const values{1, 2, 3};
    auto const position = ::foundation::core::find_lower_bound_by_key(
        values.view(),
        [kept = ::foundation::core::View<int const>{}](int const& value) mutable noexcept {
            kept = ::foundation::core::View<int const>{};
            return kept.size() == 0 ? value : 0;
        },
        2);
    return static_cast<int>(position);
}
