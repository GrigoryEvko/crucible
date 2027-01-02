// One member has one writing role, also when its type lets two threads write it.

#include <foundation/core/Atomic.h>
#include <foundation/core/OwnerParts.h>

namespace core = ::foundation::core;

struct Owner {
    core::Atomic<unsigned> count{0};

    using First = core::PartRole<core::Writes<^^Owner::count>>;
    using Second = core::PartRole<core::Writes<^^Owner::count>, core::Reads<>>;
    using parts_plan = core::PartPlan<Owner, core::Beside<>, core::AtRest<>, First, Second>;
};

int main() {
    Owner owner{};
    return static_cast<int>(core::mint_owner_parts<Owner::First>(owner).get<^^Owner::count>().load_acquire());
}
