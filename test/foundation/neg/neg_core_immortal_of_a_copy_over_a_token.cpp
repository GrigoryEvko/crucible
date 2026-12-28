// Negative compile test.  This file must fail to compile.
//
// The class writes a copy of its own, so it looks like a value that each owner can drop.
// It holds a permission, and an Immortal would lose that permission in silence.  fill
// reads the parts of the class and refuses it (HoldsNoLinearValue of foundation/Linear.h).

#include <foundation/core/Immortal.h>
#include <foundation/effects/Row.h>
#include <foundation/permissions/Permission.h>

#include <utility>

namespace {
struct Seat {
    using permission_row = ::foundation::effects::Row<>;
};
inline auto seat() noexcept { return ::foundation::permissions::mint_permission_root<Seat>(); }
struct CopiesASeat {
    decltype(seat()) held;
    explicit CopiesASeat(decltype(seat())&& given) noexcept : held{std::move(given)} {}
    CopiesASeat(CopiesASeat&&) noexcept = default;
    CopiesASeat(CopiesASeat const&) noexcept : held{seat()} {}
};
}  // namespace

int main() {
    static ::foundation::core::Immortal<CopiesASeat> holder{};
    static_cast<void>(holder.fill(seat()));
    return 0;
}
