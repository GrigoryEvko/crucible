// One role writes a plain number while another role reads it, which is a data race.

#include <foundation/core/OwnerParts.h>

namespace core = ::foundation::core;

struct Owner {
    int shared = 0;

    using First = core::PartRole<core::Writes<^^Owner::shared>>;
    using Second = core::PartRole<core::Reads<^^Owner::shared>>;
    using parts_plan = core::PartPlan<Owner, core::Beside<>, core::AtRest<>, First, Second>;
};

int main() {
    Owner owner{};
    return core::mint_owner_parts<Owner::Second>(owner).get<^^Owner::shared>();
}
