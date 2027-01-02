// A member at rest is free only while no role runs, so no role names it.

#include <foundation/core/OwnerParts.h>

namespace core = ::foundation::core;

struct Owner {
    int thread = 0;

    using First = core::PartRole<core::Writes<^^Owner::thread>>;
    using parts_plan = core::PartPlan<Owner, core::Beside<>, core::AtRest<^^Owner::thread>, First>;
};

int main() {
    Owner owner{};
    return core::mint_owner_parts<Owner::First>(owner).get<^^Owner::thread>();
}
