// Negative-compile test. This file must fail to compile.
//
// A padding byte has no value, so no check can prove that T{} gives it the
// zero of a fresh page.  The zero mint refuses an element with padding.
//
// Expected diagnostic: the constraints of CanMintZeroPageArray are not
// satisfied.

#include <foundation/alloc/PageOwners.h>
#include <foundation/effects/Effect.h>

#include <cstdint>

namespace {

struct TagThenCount {
    std::uint8_t tag{};
    std::uint64_t count{};
};

}  // namespace

int main() {
    auto rows = ::foundation::alloc::mint_zero_page_array<TagThenCount, 64>(
        ::foundation::effects::testing::test().alloc, ::foundation::os::ReserveAlignment::page);
    static_cast<void>(rows);
    return 0;
}
