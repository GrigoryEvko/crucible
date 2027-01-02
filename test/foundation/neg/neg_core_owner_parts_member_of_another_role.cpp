// A role reaches only the members that its lists name, so the parts of one role give no state
// of another one.

#include <foundation/core/OwnerParts.h>

namespace core = ::foundation::core;

struct Owner {
    int first = 0;
    int second = 0;

    using First = core::PartRole<core::Writes<^^Owner::first>>;
    using Second = core::PartRole<core::Writes<^^Owner::second>>;
    using parts_plan = core::PartPlan<Owner, core::Beside<>, core::AtRest<>, First, Second>;
};

int main() {
    Owner owner{};
    auto const parts = core::mint_owner_parts<Owner::First>(owner);
    parts.get<^^Owner::second>() = 1;
    return owner.second;
}
