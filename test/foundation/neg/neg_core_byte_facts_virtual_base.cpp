// Negative-compile test. This file must fail to compile.
//
// A class with a virtual base holds the address of a table of the program, and
// the trait of a polymorphic class does not see it.  A copy of such bytes into a
// file or into another process gives an address that names nothing there.

#include <foundation/core/ByteFacts.h>

struct SharedRoot {
    int number = 0;
};
struct WithVirtualBase : virtual SharedRoot {
    int own = 0;
};

int main() {
    constexpr bool holds_address =
        ::foundation::core::byte_facts_of(^^WithVirtualBase).holds(::foundation::core::ByteKind::address);
    return holds_address ? 1 : 0;
}
