// Negative-compile test. This file must fail to compile.
//
// This class holds the slots of a FixedList with no list around them.  It keeps
// a count, but no door of the base writes that count, so a reader could take a
// slot with no value for a live one.  The record trusts the count of a class of
// the base alone.

#include <foundation/core/ByteFacts.h>
#include <foundation/core/List.h>

#include <cstddef>

struct OwnList {
    ::foundation::core::detail::ListSlots<int, 4> slots{};
    std::size_t count = 0;
};

int main() {
    constexpr bool holds_padding =
        ::foundation::core::byte_facts_of(^^OwnList).holds(::foundation::core::ByteKind::unnamed_padding);
    return holds_padding ? 1 : 0;
}
