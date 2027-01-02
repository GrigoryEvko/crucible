// The mint gives parts only to a role that the plan names, because the plan proves the lists of its
// own roles only.

#include <foundation/core/OwnerParts.h>

namespace core = ::foundation::core;

struct Owner {
    int state = 0;

    using First = core::PartRole<core::Writes<^^Owner::state>>;
    using parts_plan = core::PartPlan<Owner, core::Beside<>, core::AtRest<>, First>;
};
using Forged = core::PartRole<core::Writes<^^Owner::state>, core::Reads<>>;

int main() {
    Owner owner{};
    static_cast<void>(core::mint_owner_parts<Forged>(owner));
    return 0;
}
