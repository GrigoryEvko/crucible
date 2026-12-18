// Negative-compile test. This file must fail to compile.
//
// The box mint builds the object that its build gives in place, with no copy
// and no move.  A build that gives another type would need a conversion, so
// the mint refuses it.
//
// Expected diagnostic: the constraints of CanMintPageBox are not satisfied.

#include <foundation/alloc/PageOwners.h>
#include <foundation/effects/Effect.h>

#include <cstdint>

int main() {
    auto box = ::foundation::alloc::mint_page_box<std::uint64_t>(::foundation::effects::testing::test().alloc,
                                                                 ::foundation::os::ReserveAlignment::page,
                                                                 []() noexcept { return 7; });
    static_cast<void>(box);
    return 0;
}
