// The function of flat_map of a walk keeps a Ref of the element that it reads
// in a variable that it captures by reference.  An element of a walk can be
// a value of the walk, which ends at the next element, so the kept Ref would
// name a value that no longer exists.  The store twin of the adapter
// (StoringBody of foundation/core/DoorGates.h) refuses the function with its
// reason.

#include <foundation/core/Array.h>
#include <foundation/core/Choice.h>
#include <foundation/core/Ref.h>
#include <foundation/core/Walk.h>

int main() {
    ::foundation::core::FixedArray<int, 3> const values{1, 2, 3};
    ::foundation::core::FixedArray<int, 2> const inner{4, 5};
    ::foundation::core::Option<::foundation::core::Ref<int const>> kept{::foundation::core::none};
    auto const count =
        values.view()
            .walk()
            .flat_map([&kept, run = inner.view()](int const& value) noexcept {
                kept = ::foundation::core::some(::foundation::core::erase_brand(::foundation::core::to(value)));
                return run.walk();
            })
            .count();
    return static_cast<int>(count);
}
