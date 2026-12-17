// Negative-compile test. This file must fail to compile.
//
// convert gives a count of a domain as a count of elements, and back.  It
// refuses the step from one domain to another, which would count the slots
// of a slab as words of an envelope.

#include <foundation/core/Quantity.h>

#include <cstdint>

namespace {
struct SlotDomain final {};
struct WordDomain final {};
}  // namespace

int main() {
    ::foundation::core::CountOf<SlotDomain, std::uint16_t> const slots{std::uint16_t{3}};
    auto const words = ::foundation::core::convert<::foundation::core::unit::Count<WordDomain>>(slots);
    return words.is_some() ? 0 : 1;
}
