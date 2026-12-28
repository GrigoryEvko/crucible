// Negative compile test.  This file must fail to compile.
//
// The end of a full slot ends the value in it with no consume, so a permission that no
// thread took would be lost in silence.  fill refuses a linear value
// (HoldsNoLinearValue of foundation/Linear.h).

#include <foundation/SoleWriterProof.h>
#include <foundation/core/HandoffSlot.h>
#include <foundation/effects/Row.h>
#include <foundation/permissions/Permission.h>

namespace {
struct Seat {
    using permission_row = ::foundation::effects::Row<>;
};
struct SeatRole final {};

class SeatFiller final {
public:
    using Token = decltype(::foundation::permissions::mint_permission_root<Seat>());
    using Slot = ::foundation::core::HandoffSlot<Token, SeatFiller, SeatRole>;

    [[nodiscard]] static ::foundation::core::Option<Token> fill(Slot& slot, Token&& token) noexcept {
        return slot.fill(::foundation::SoleWriterProof<SeatFiller, SeatRole>{}, static_cast<Token&&>(token));
    }
};
}  // namespace

int main() { return 0; }
