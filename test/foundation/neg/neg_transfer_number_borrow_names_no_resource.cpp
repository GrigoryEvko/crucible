// A class states refers{} and refers_by_number{}, and it holds only a number,
// but it has no type argument that names the resource of the kernel.  The
// end of the owner of a resource ends each borrow of its number, so a rule
// finds such a borrow by its resource.  With no resource, the borrow names
// nothing, and the walk of the parts of a type stops the build.

#include <foundation/Transfer.h>
#include <foundation/core/Choice.h>

#include <cstdint>

struct[[= ::foundation::transfer::refers{}]][[= ::foundation::transfer::refers_by_number{}]] NoResourceRef {
    std::uint64_t descriptor = 0;
};

int main() { return ::foundation::core::HoldsNoBorrow<NoResourceRef> ? 1 : 0; }
