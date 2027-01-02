// The parts borrow the owner, so the mint takes no temporary owner, which ends before they do.

#include <foundation/core/OwnerParts.h>

namespace core = ::foundation::core;

struct Owner {
    int state = 0;

    using First = core::PartRole<core::Writes<^^Owner::state>>;
    using parts_plan = core::PartPlan<Owner, core::Beside<>, core::AtRest<>, First>;
};

int main() {
    static_cast<void>(core::mint_owner_parts<Owner::First>(Owner{}));
    return 0;
}
