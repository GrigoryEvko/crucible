// A member of a named class holds a fresh brand in a type argument.  A fresh
// brand names one mint site, and a named class that holds it takes the brand
// out of the scope of the code that minted it.  The read of the parts of the
// class (foundation/core/TypeParts.h) stops the build.

#include <foundation/Brand.h>
#include <foundation/core/Choice.h>

template <class Brand>
struct Stamp {
    int value = 0;
};

using Brand = CRUCIBLE_FRESH_BRAND;

struct Holder {
    Stamp<Brand> stamp{};
};

int main() { return ::foundation::core::HoldsNoBorrow<Holder> ? 1 : 0; }
