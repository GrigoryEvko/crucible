// A list of the plan names only members of the owner, so a member of another class stops the build.

#include <foundation/core/OwnerParts.h>

namespace core = ::foundation::core;

struct Stranger {
    int state = 0;
};
struct Owner {
    int state = 0;

    using First = core::PartRole<core::Writes<^^Owner::state, ^^Stranger::state>>;
    using parts_plan = core::PartPlan<Owner, core::Beside<>, core::AtRest<>, First>;
};

int main() {
    Owner owner{};
    return core::mint_owner_parts<Owner::First>(owner).get<^^Owner::state>();
}
