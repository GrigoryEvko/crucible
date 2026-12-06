// The result of an rvalue match borrows no part of an alternative.  The match
// judges the object that a borrow names by its type, and a byte can be a part
// of each object, so it refuses each borrow of bytes, also a TextView of a
// string literal, which outlives the match.

#include <foundation/core/OneOf.h>

enum class Code : unsigned char {
    closed
};

int main() {
    ::foundation::core::TextView const chosen = ::foundation::core::OneOf<int, Code>{7}.match(
        [](int) noexcept { return ::foundation::core::TextView{"first"}; },
        [](Code) noexcept { return ::foundation::core::TextView{"second"}; });
    return chosen.size() == 5 ? 0 : 1;
}
