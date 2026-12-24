// Negative-compile test. This file must fail to compile.
//
// No rule of the record names a decimal number, so the record has no answer for
// its bytes, and it takes no default.  The messages name the type, the class
// that holds it and the member.

#include <foundation/core/ByteFacts.h>

using Decimal = float __attribute__((mode(DD)));

struct HoldsDecimal {
    int first = 0;
    Decimal amount{};
};

int main() {
    constexpr bool holds_padding =
        ::foundation::core::byte_facts_of(^^HoldsDecimal).holds(::foundation::core::ByteKind::unnamed_padding);
    return holds_padding ? 1 : 0;
}
