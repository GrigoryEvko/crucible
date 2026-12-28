// Negative compile test.  This file must fail to compile.
//
// The end of a page box releases its pages with no call for its object.  A permission
// has a trivial destructor, so the box would lose it in silence, and the owner of the
// pages refuses it (HoldsNoLinearValue of foundation/Linear.h).

#include <foundation/alloc/PageOwners.h>
#include <foundation/effects/Effect.h>
#include <foundation/effects/Row.h>
#include <foundation/permissions/Permission.h>

namespace {
struct Seat {
    using permission_row = ::foundation::effects::Row<>;
};
inline auto seat() noexcept { return ::foundation::permissions::mint_permission_root<Seat>(); }
}  // namespace

int main() {
    auto box = ::foundation::alloc::mint_page_box<decltype(seat())>(::foundation::effects::testing::test().alloc,
                                                                    ::foundation::os::ReserveAlignment::page,
                                                                    []() noexcept { return seat(); });
    static_cast<void>(box);
    return 0;
}
