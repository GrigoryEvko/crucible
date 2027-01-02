// Two plans of one owner can each hold their facts and still give one member two writers.  So the
// class names its one plan, and a role of another plan gets no parts.

#include <foundation/core/OwnerParts.h>

namespace core = ::foundation::core;

struct Owner {
    int state = 0;
    int count = 0;

    using First = core::PartRole<core::Writes<^^Owner::state>>;
    using parts_plan = core::PartPlan<Owner, core::Beside<>, core::AtRest<^^Owner::count>, First>;
};
using Second = core::PartRole<core::Writes<^^Owner::state>, core::Writes<^^Owner::count>>;
using SecondPlan = core::PartPlan<Owner, core::Beside<>, core::AtRest<>, Second>;
static_assert(core::holds_plan_facts_v<Owner::parts_plan> && core::holds_plan_facts_v<SecondPlan>);

int main() {
    Owner owner{};
    static_cast<void>(core::mint_owner_parts<Owner::First>(owner));
    static_cast<void>(core::mint_owner_parts<Second>(owner));
    return 0;
}
