// Negative-compile test. This file must fail to compile.
//
// A count of the slots of a slab and a count of the words of an envelope are
// counts of two domains.  Their sum counts nothing, so checked_add refuses
// it.

#include <foundation/core/Quantity.h>

#include <cstdint>

namespace {
struct SlotDomain final {};
struct WordDomain final {};
}  // namespace

int main() {
    ::foundation::core::CountOf<SlotDomain, std::uint16_t> const slots{std::uint16_t{3}};
    ::foundation::core::CountOf<WordDomain, std::uint16_t> const words{std::uint16_t{4}};
    return ::foundation::core::checked_add(slots, words).is_some() ? 0 : 1;
}
