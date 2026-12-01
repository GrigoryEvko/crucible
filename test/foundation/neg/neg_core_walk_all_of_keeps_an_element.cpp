// The test of all_of of a walk keeps a Ref of the element that it reads in a
// variable that it captures by reference.  An element of a walk can be a
// value of the walk, which ends at the next element, so the kept Ref would
// name a value that no longer exists.  The store twin of the terminal
// (StoringBody of foundation/core/DoorGates.h) refuses the test with its
// reason.

#include <foundation/core/Array.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Ref.h>
#include <foundation/core/Walk.h>

int main() {
    ::foundation::core::FixedArray<int, 3> const values{1, 2, 3};
    ::foundation::core::Option<::foundation::core::Ref<int const>> kept{::foundation::core::none};
    bool const is_each = values.view().walk().all_of([&kept](int const& value) noexcept {
        kept = ::foundation::core::some(::foundation::core::erase_brand(::foundation::core::to(value)));
        return value > 0;
    });
    return is_each ? 1 : 0;
}
