// The key of an OpaqueLifetime band has a private constructor, and only its
// door mint_opaque_lifetime_key makes one.  A key that a caller builds itself
// does not compile.

#include <fixy/Bands.h>

int main() {
    [[maybe_unused]] decltype(fixy::mint_opaque_lifetime_key()) forged{};
    return 0;
}
