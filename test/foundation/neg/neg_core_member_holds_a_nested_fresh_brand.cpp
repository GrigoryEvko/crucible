// A member of a named class holds a fresh brand at the second depth of its
// type arguments.  The read of the parts of the class
// (foundation/core/TypeParts.h) reads each depth, and stops the build.

#include <foundation/Brand.h>
#include <foundation/core/Choice.h>

template <class Brand>
struct Stamp {
    int value = 0;
};

using Brand = CRUCIBLE_FRESH_BRAND;

struct Holder {
    int count = 0;
    ::foundation::core::Option<Stamp<Brand>> stamp{};
};

int main() { return ::foundation::core::HoldsNoBorrow<Holder> ? 1 : 0; }
