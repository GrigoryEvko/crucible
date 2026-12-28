// Negative compile test.  This file must fail to compile.
//
// An Immortal never ends its object, so no code consumes a permission in it, and the
// permission is lost in silence.  fill refuses a linear type (HoldsNoLinearValue of
// foundation/Linear.h).

#include <foundation/core/Immortal.h>
#include <foundation/effects/Row.h>
#include <foundation/permissions/Permission.h>

namespace {
struct Seat {
    using permission_row = ::foundation::effects::Row<>;
};
inline auto seat() noexcept { return ::foundation::permissions::mint_permission_root<Seat>(); }
}  // namespace

int main() {
    static ::foundation::core::Immortal<decltype(seat())> holder{};
    static_cast<void>(holder.fill(seat()));
    return 0;
}
