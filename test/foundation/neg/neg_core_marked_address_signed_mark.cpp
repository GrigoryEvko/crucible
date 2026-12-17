// Negative-compile test. This file must fail to compile.
//
// The mark of a marked address joins the low bits of an unsigned word.  A
// mark enum of a signed type would widen with its sign into the bits of the
// address, so the mint refuses it.

#include <foundation/core/MarkedAddress.h>

#include <cstdint>

namespace {

struct HeadTag final {};

enum class SignedMark : std::int8_t {
    none,
    erased,
};

}  // namespace

int main() {
    auto const head = ::foundation::core::mint_marked_address<HeadTag, SignedMark>(std::uint64_t{0x1000});
    return head.is_some() ? 0 : 1;
}
