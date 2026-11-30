// The key of a Wait band has a private constructor, and only its door
// mint_wait_key makes one.  A key that a caller builds itself does not
// compile.

#include <fixy/Bands.h>

int main() {
    [[maybe_unused]] decltype(fixy::mint_wait_key()) forged{};
    return 0;
}
