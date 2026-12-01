// An argument of the value door build_at of a FixedArray is a View of the
// array.  The function reads the elements through it, and the door cannot
// read them all into its frame first, while the new element takes the storage
// of the old one.  The door refuses each argument that names the array, or
// holds a reference, a pointer or a borrow of the array or of an element of
// it.  A const reference to one element passes: the door reads it first.

#include <foundation/core/Array.h>
#include <foundation/core/Index.h>
#include <foundation/core/Region.h>

namespace {

struct Slot {
    int value = 0;
    int twice = 0;
};

}  // namespace

int main() {
    ::foundation::core::FixedArray<Slot, 2> slots{};
    slots.build_at(
        ::foundation::core::index<0>(),
        [](::foundation::core::View<Slot const, 2> run) noexcept {
            return Slot{.value = run.size() > 1 ? 1 : 0, .twice = 0};
        },
        slots.view());
    return slots.at(::foundation::core::index<0>()).value;
}
