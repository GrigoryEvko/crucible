// Only the members of BandDoor build its key, and its members are private.
// A caller that builds the key of BandDoor itself does not compile.

#include <fixy/Bands.h>

int main() {
    [[maybe_unused]] ::foundation::algebra::grade_key<fixy::BandDoor> forged{};
    return 0;
}
