// Each member of the owner stands in a list, so a new member with no stated thread stops the build.

#include <foundation/core/OwnerParts.h>

namespace core = ::foundation::core;

struct Owner {
    int state = 0;
    int forgotten = 0;

    using First = core::PartRole<core::Writes<^^Owner::state>>;
    using parts_plan = core::PartPlan<Owner, core::Beside<>, core::AtRest<>, First>;
};

int main() {
    Owner owner{};
    return core::mint_owner_parts<Owner::First>(owner).get<^^Owner::state>();
}
