// The key of a DetSafe band has a private constructor: only a grant of a door
// that computes the value, and the test door, make one.  A key that a caller
// builds itself does not compile.

#include <fixy/Bands.h>

int main() {
    [[maybe_unused]] fixy::DetSafeKey forged{};
    return 0;
}
