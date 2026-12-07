// A member of a named class holds a scope brand in a type argument.  A scope
// brand names one call of its mint, and an object of a named class can
// outlive that call.  The read of the parts of the class
// (foundation/core/TypeParts.h) stops the build.

#include <foundation/Brand.h>
#include <foundation/core/Choice.h>

template <class Brand>
struct Stamp {
    int value = 0;
};

using Brand = CRUCIBLE_SCOPE_BRAND;

struct Holder {
    Stamp<Brand> stamp{};
};

int main() { return ::foundation::core::HoldsNoBorrow<Holder> ? 1 : 0; }
