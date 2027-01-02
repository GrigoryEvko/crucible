// The query of the members of a class gives none of a base, so an owner whose base holds data has
// a member in no list, and the plan refuses it.

#include <foundation/core/OwnerParts.h>

namespace core = ::foundation::core;

struct Counts {
    int forgotten = 0;
};
struct Owner : Counts {
    int state = 0;

    using First = core::PartRole<core::Writes<^^Owner::state>>;
    using parts_plan = core::PartPlan<Owner, core::Beside<>, core::AtRest<>, First>;
};

int main() {
    Owner owner{};
    return core::mint_owner_parts<Owner::First>(owner).get<^^Owner::state>();
}
