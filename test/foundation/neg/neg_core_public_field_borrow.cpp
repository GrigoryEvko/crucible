// Negative compile test.  This file must fail to compile.
//
// read_public_field gives a copy of the value of a field (foundation/core/FieldPairs.h).  A View
// is a borrow, so its copy would leave the object with no lifetime of the array that it reads.
//
// Expected diagnostic: the constraint PublicFieldOf does not hold for a field with a borrow.

#include <foundation/core/FieldPairs.h>
#include <foundation/core/Region.h>

#include <cstdint>

struct Window {
    ::foundation::core::View<std::uint32_t const> rows{};
};

int main() {
    Window const window{};
    return static_cast<int>(::foundation::core::read_public_field<^^Window::rows>(window).size());
}
