// A member of a read list comes as a reference to const, so the role cannot write it.

#include <foundation/core/OwnerParts.h>

namespace core = ::foundation::core;

struct Owner {
    int state = 0;
    int const limit = 8;
    int budget = 0;

    using First = core::PartRole<core::Writes<^^Owner::state>, core::Reads<^^Owner::limit, ^^Owner::budget>>;
    using parts_plan = core::PartPlan<Owner, core::Beside<>, core::AtRest<>, First>;
};

int main() {
    Owner owner{};
    auto const parts = core::mint_owner_parts<Owner::First>(owner);
    parts.get<^^Owner::budget>() = 1;
    return owner.budget;
}
