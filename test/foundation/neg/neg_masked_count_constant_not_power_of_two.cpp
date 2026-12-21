// MaskedCount::constant<Count>() takes a power of two.  The mask of a count
// that is no power of two would let a masked key name no element, so the
// constant count of three does not compile.

#include <foundation/core/Array.h>

int main() {
    auto const count = ::foundation::core::MaskedCount::constant<3>();
    return static_cast<int>(count.raw());
}
