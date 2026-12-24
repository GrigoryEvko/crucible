// Negative-compile test. This file must fail to compile.
//
// This union outside the base states by hand that a count tells which of its
// members holds a value.  No check reads such a count, so the mark would hide a
// union with no tag.

#include <foundation/core/ByteFacts.h>
#include <foundation/core/ByteMarks.h>

#include <cstdint>

union[[= ::foundation::core::counted_slots{}]] NumberOrReal {
    std::uint32_t number;
    float real;
};

int main() {
    constexpr bool holds_padding =
        ::foundation::core::byte_facts_of(^^NumberOrReal).holds(::foundation::core::ByteKind::unnamed_padding);
    return holds_padding ? 1 : 0;
}
