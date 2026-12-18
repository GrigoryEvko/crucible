// Negative-compile test. This file must fail to compile.
//
// The zero mint starts each element over zero bytes with no write.  An
// element whose default member initializer is not zero would start with a
// value that T{} does not give, so the mint refuses it.
//
// Expected diagnostic: the constraints of CanMintZeroPageArray are not
// satisfied.

#include <foundation/alloc/PageOwners.h>
#include <foundation/effects/Effect.h>

#include <cstdint>

namespace {

struct CountFromSeven {
    std::uint32_t count = 7;
};

}  // namespace

int main() {
    auto rows = ::foundation::alloc::mint_zero_page_array<CountFromSeven, 64>(
        ::foundation::effects::testing::test().alloc, ::foundation::os::ReserveAlignment::page);
    static_cast<void>(rows);
    return 0;
}
