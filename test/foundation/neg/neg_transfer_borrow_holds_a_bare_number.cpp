// A class states refers{} and holds only a number.  No pointer and no
// reference names the object that it borrows, so no rule can follow the
// borrow to its owner.  A class that refers to a resource of the kernel by
// its number states refers_by_number{}, and the walk of the parts of a type
// (foundation/core/TypeParts.h) stops the build at each other such class.

#include <foundation/Transfer.h>
#include <foundation/core/Choice.h>

#include <cstdint>

struct[[= ::foundation::transfer::refers{}]] BareNumberRef {
    std::uint64_t descriptor = 0;
};

int main() { return ::foundation::core::HoldsNoBorrow<BareNumberRef> ? 1 : 0; }
