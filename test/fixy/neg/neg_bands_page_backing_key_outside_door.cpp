// The key of a PageBacking band has a private constructor.  Only the grant of
// the door that read the census of a span, and the test door, make one.  A
// key that a caller builds itself does not compile.

#include <fixy/Bands.h>

int main() {
    [[maybe_unused]] fixy::PageBackingKey forged{};
    return 0;
}
