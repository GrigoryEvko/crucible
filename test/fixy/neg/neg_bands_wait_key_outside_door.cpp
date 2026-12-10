// The key of a Wait band has a private constructor, and only the test door
// makes one, because no door of the tree computes such a value.  A key that a
// caller builds itself does not compile.

#include <fixy/Bands.h>

int main() {
    [[maybe_unused]] fixy::WaitKey forged{};
    return 0;
}
