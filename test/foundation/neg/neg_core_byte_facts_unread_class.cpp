// Negative-compile test. This file must fail to compile.
//
// The definition of this class is not visible, so the record cannot tell what
// its bytes are.  It gives no answer, because a unit that completes the class
// could get a different one.

#include <foundation/core/ByteFacts.h>

struct Later;

int main() {
    constexpr bool holds_address =
        ::foundation::core::byte_facts_of(^^Later).holds(::foundation::core::ByteKind::address);
    return holds_address ? 1 : 0;
}
