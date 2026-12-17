// Negative-compile test. This file must fail to compile.
//
// The marks of a marked address hold the values 0 to N - 1, so each value of
// the mark bits names one mark.  A mark enum with a gap leaves a value of the
// bits with no enumerator, and mark() could give it.  The mint refuses it.

#include <foundation/core/MarkedAddress.h>

#include <cstdint>

namespace {

struct HeadTag final {};

enum class Gap : std::uint8_t {
    none = 0,
    far = 2,
};

}  // namespace

int main() {
    auto const head = ::foundation::core::mint_marked_address<HeadTag, Gap>(std::uint64_t{0x1000});
    return head.is_some() ? 0 : 1;
}
