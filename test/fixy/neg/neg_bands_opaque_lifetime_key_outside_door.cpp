// The key of an OpaqueLifetime band has a private constructor, and only the
// test door makes one, because no door of the tree computes such a value.  A
// key that a caller builds itself does not compile.

#include <fixy/Bands.h>

int main() {
    [[maybe_unused]] fixy::OpaqueLifetimeKey forged{};
    return 0;
}
