// The key of an AllocClass band has a private constructor, and only its door
// mint_alloc_class_key makes one.  A key that a caller builds itself does not
// compile.

#include <fixy/Bands.h>

int main() {
    [[maybe_unused]] decltype(fixy::mint_alloc_class_key()) forged{};
    return 0;
}
