// The predicate of find_if is an rvalue that holds a View by value, and its call is
// not const.  The scan calls it for each element, so a call can store a View of its
// own local in the predicate, and the next call reads it.  The scan refuses it
// (RepeatGates of foundation/core/DoorGates.h).

#include <foundation/core/Algorithms.h>
#include <foundation/core/Array.h>
#include <foundation/core/Region.h>

int main() {
    ::foundation::core::FixedArray<int, 3> const values{1, 2, 3};
    auto const found = ::foundation::core::find_if(
        values.view(), [kept = ::foundation::core::View<int const>{}](int const& value) mutable noexcept {
            kept = ::foundation::core::View<int const>{};
            return kept.size() == 0 && value == 2;
        });
    return static_cast<int>(found.is_some());
}
