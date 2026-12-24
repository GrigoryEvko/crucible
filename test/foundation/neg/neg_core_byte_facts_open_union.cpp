// Negative-compile test. This file must fail to compile.
//
// The union of this class has no tag, so no reader can tell whether its bytes
// hold the number or the float.  The record of the bytes stops the build, and it
// names the union and not the class that holds it.

#include <foundation/core/ByteFacts.h>

#include <cstdint>

union NumberOrReal {
    std::uint32_t number;
    float real;
};
struct HoldsTheUnion {
    std::uint64_t first = 0;
    NumberOrReal second{};
};

int main() {
    constexpr bool holds_padding =
        ::foundation::core::byte_facts_of(^^HoldsTheUnion).holds(::foundation::core::ByteKind::unnamed_padding);
    return holds_padding ? 1 : 0;
}
