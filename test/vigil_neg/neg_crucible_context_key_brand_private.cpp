// Negative-compile test.  This file must fail to compile.
//
// Code outside a context names the brand of the key of the context.  With the
// brand it could name the type of the key, and a root door mints a key of each
// brand that a body names.  The alias of the brand is private, and the brand is
// a private member class of the holder key, so no code outside the context
// names it.

#include <crucible/CrucibleContext.h>

int main() {
    using Brand = crucible::CrucibleContext::key_brand;
    static_cast<void>(sizeof(Brand));
    return 0;
}
