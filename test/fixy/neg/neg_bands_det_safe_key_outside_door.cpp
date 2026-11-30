// The key of a DetSafe band has a private constructor, and only its door
// mint_det_safe_key makes one.  A key that a caller builds itself does not
// compile.

#include <fixy/Bands.h>

int main() {
    [[maybe_unused]] decltype(fixy::mint_det_safe_key()) forged{};
    return 0;
}
