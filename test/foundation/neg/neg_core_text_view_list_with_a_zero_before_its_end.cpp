// A zero byte inside a text cuts it for a reader that stops at a zero.  The
// compiler does not fold the length of an array that is no string literal, such
// as the array of a braced list, so a loop reads that array, and it refuses the
// same zero.

#include <foundation/core/Text.h>

int main() {
    constexpr ::foundation::core::TextView text{{'a', '\0', 'c', '\0'}};
    return static_cast<int>(text.size());
}
