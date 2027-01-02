// Two roles read a const Ref, and through it each of them can write one plain number.

#include <foundation/core/OwnerParts.h>
#include <foundation/core/Ref.h>

namespace core = ::foundation::core;

struct NumberBrand final {};

struct Owner {
    core::Ref<int, NumberBrand> const number;

    using First = core::PartRole<core::Reads<^^Owner::number>>;
    using Second = core::PartRole<core::Reads<^^Owner::number>, core::Writes<>>;
    using parts_plan = core::PartPlan<Owner, core::Beside<>, core::AtRest<>, First, Second>;
};

inline int read_number(Owner& owner) noexcept {
    return *core::mint_owner_parts<Owner::First>(owner).get<^^Owner::number>();
}

int main() { return 0; }
